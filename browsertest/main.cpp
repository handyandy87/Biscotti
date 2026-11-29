// browsertest: what a browser gets from the engine, checked on the console. It loads one test page
// after another from its content folder, drives each through the engine's API and logs every check
// to sd:/wiiu/browsertest/results.txt, and what a page painted goes to
// sd:/wiiu/browsertest/shots/<test>-<name>.png where a check wants it looked at. Every line also goes
// out through OSReport, so the system log has it too, and both screens show the log. The checks are
// in checks/, a file for each part of the engine.
//
// The engine runs on its own thread with an 8 MiB stack on core 1, one priority below the main
// thread, the way webtest runs it, and the main thread only answers HOME and draws the log. A
// watchdog on core 0 reports every thread's state when either of them stops for three seconds.

#include "browsertest.h"
#include "envfile.h"
#include "watchdog.h"

#include <cairo.h>

#include <coreinit/debug.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <proc_ui/procui.h>
#include <whb/log.h>
#include <whb/log_console.h>
#include <whb/proc.h>

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <malloc.h>
#include <wiiucompat.h>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace browsertest {

namespace {

// No fs: in front: wut makes fs: the default device, and fontconfig and WebKit's path handling only
// take a path as absolute when it starts with a slash.
const char* const kDir = "/vol/external01/wiiu/browsertest";
constexpr uint32_t kStackSize = 8 * 1024 * 1024;
constexpr int kViewWidth = 1280;
constexpr int kViewHeight = 720;

// Once the engine thread runs, the main thread only takes screenLock, and the file has a lock of its
// own, so a write the SD card is slow to finish can hold up the checks but never HOME.
std::mutex screenLock;
std::deque<std::string> screenLines;
std::mutex resultsLock;
FILE* resultsFile;

std::atomic<bool> quitting { false };
std::atomic<bool> engineDone { false };

struct Watched {
    Biscotti::View* view;
    const uint32_t* pixels;
    int stride;
};
std::vector<Watched> watched;

std::string testName = "startup";
unsigned checks;
unsigned failures;

struct Registered {
    int order;
    void (*run)();
};

std::vector<Registered>& registered()
{
    static std::vector<Registered> sets;
    return sets;
}

// WebKit writes to stderr unbuffered but never syncs it, so that happens here, once a second at
// most, on the engine's thread rather than the main one.
void syncStderr()
{
    static double last;
    double now = nowMs();
    if (now - last < 1000)
        return;
    last = now;
    fsync(fileno(stderr));
}

// By index, since a page can open a window, and with it a Tab to watch, from inside a paint.
void paintWatched()
{
    for (size_t index = 0; index < watched.size(); ++index) {
        watched[index].view->paint([&](const uint32_t* pixels, int stride, int, int, int, int) {
            watched[index].pixels = pixels;
            watched[index].stride = stride;
        });
    }
}

} // namespace

double nowMs()
{
    return OSTicksToMicroseconds(OSGetSystemTime()) / 1000.0;
}

int viewWidth()
{
    return kViewWidth;
}

int viewHeight()
{
    return kViewHeight;
}

CheckSet::CheckSet(int order, void (*run)())
{
    registered().push_back({ order, run });
}

void logLine(const char* fmt, ...)
{
    char buffer[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);
    OSReport("browsertest: %s\n", buffer);

    {
        std::lock_guard<std::mutex> locker(resultsLock);
        if (resultsFile) {
            fputs(buffer, resultsFile);
            fputc('\n', resultsFile);
            fflush(resultsFile);
            // Without it the SD card only learns the file's new length when the file closes, which a
            // console switched off during a hang never does.
            fsync(fileno(resultsFile));
        }
    }
    std::lock_guard<std::mutex> locker(screenLock);
    screenLines.push_back(buffer);
}

bool waitFor(const std::function<bool()>& done, double seconds)
{
    double end = nowMs() + seconds * 1000;
    while (!done()) {
        if (quitting || nowMs() > end)
            return false;
        Biscotti::iterate();
        paintWatched();
        engineBeat();
        syncStderr();
        OSSleepTicks(OSMillisecondsToTicks(5));
    }
    return true;
}

void idle(double seconds)
{
    waitFor([] { return false; }, seconds);
}

void watch(Biscotti::View& view)
{
    watched.push_back({ &view, nullptr, 0 });
}

void unwatch(Biscotti::View& view)
{
    watched.erase(std::remove_if(watched.begin(), watched.end(), [&](const Watched& entry) { return entry.view == &view; }), watched.end());
}

// view's entry once everything watched has painted again, or null when view isn't watched or hasn't
// painted.
const Watched* painted(Biscotti::View& view)
{
    paintWatched();
    auto entry = std::find_if(watched.begin(), watched.end(), [&](const Watched& candidate) { return candidate.view == &view; });
    if (entry == watched.end() || !entry->pixels)
        return nullptr;
    return &*entry;
}

bool snapshot(Biscotti::View& view, const std::string& name)
{
    auto* entry = painted(view);
    if (!entry)
        return false;
    cairo_surface_t* surface = cairo_image_surface_create_for_data(reinterpret_cast<unsigned char*>(const_cast<uint32_t*>(entry->pixels)),
        CAIRO_FORMAT_ARGB32, kViewWidth, kViewHeight, entry->stride);
    std::string path = std::string(kDir) + "/shots/" + testName + "-" + name + ".png";
    bool written = cairo_surface_write_to_png(surface, path.c_str()) == CAIRO_STATUS_SUCCESS;
    cairo_surface_destroy(surface);
    return written;
}

bool readPixels(Biscotti::View& view, int x, int y, int width, int height, std::vector<uint32_t>& pixels)
{
    auto* entry = painted(view);
    if (!entry || x < 0 || y < 0 || width <= 0 || height <= 0 || x + width > kViewWidth || y + height > kViewHeight)
        return false;
    pixels.clear();
    for (int row = y; row < y + height; ++row) {
        const uint32_t* line = entry->pixels + row * (entry->stride / 4);
        pixels.insert(pixels.end(), line + x, line + x + width);
    }
    return true;
}

std::string testURL(const std::string& page)
{
    return "file:///vol/content/tests/" + page;
}

std::string dataDirectory()
{
    return std::string(kDir) + "/data";
}

void beginTest(const char* name)
{
    testName = name;
    engineBeat(name);
    logLine("== %s", name);
}

bool expect(bool ok, const std::string& name, const std::string& detail)
{
    ++checks;
    if (!ok)
        ++failures;
    logLine("%s %s: %s%s%s", ok ? "PASS" : "FAIL", testName.c_str(), name.c_str(), detail.empty() ? "" : ", ", detail.c_str());
    return ok;
}

namespace {

// Puts the last line in results.txt and closes the file, before that line goes anywhere else, so a
// copy taken once it shows in the system log is whole.
void closeResults(const char* line)
{
    std::lock_guard<std::mutex> locker(resultsLock);
    if (!resultsFile)
        return;
    fputs(line, resultsFile);
    fputc('\n', resultsFile);
    fclose(resultsFile);
    resultsFile = nullptr;
}

// Each KEY=VALUE line of sd:/wiiu/browsertest/env.txt becomes an environment variable before the
// engine starts, for the engine's switches such as WEBKIT_TLS_HELLO=off or WEBKIT_HTTP2=0. It
// replaces one already set. The log names the keys and not the values.
void readEnvironment()
{
    FILE* file = fopen((std::string(kDir) + "/env.txt").c_str(), "r");
    if (!file)
        return;
    std::string text;
    char buffer[1024];
    size_t count;
    while ((count = fread(buffer, 1, sizeof(buffer), file)) > 0)
        text.append(buffer, count);
    fclose(file);
    for (auto& entry : parseEnvironment(text)) {
        setenv(entry.first.c_str(), entry.second.c_str(), 1);
        logLine("env.txt sets %s", entry.first.c_str());
    }
}

int runEngine(int, const char**)
{
    double start = nowMs();
    Biscotti::initialize(dataDirectory(), "/vol/content/resources", [](const std::string& line) {
        logLine("%s", line.c_str());
    });
    logLine("engine up in %.1f ms", nowMs() - start);
    // Roots a build's EXTRA_ROOTS named. A build without them has no file and says nothing.
    if (!access("/vol/content/extra-roots.crt", R_OK))
        logLine("extra roots %s", Biscotti::addTrustRoots("/vol/content/extra-roots.crt").c_str());

    mkdir((std::string(kDir) + "/shots").c_str(), 0777);
    auto sets = registered();
    std::stable_sort(sets.begin(), sets.end(), [](const Registered& a, const Registered& b) { return a.order < b.order; });
    watchEngine(true);
    for (auto& set : sets) {
        if (quitting)
            break;
        set.run();
    }
    char summary[96];
    snprintf(summary, sizeof(summary), "%u checks, %u failed, malloc in use %u KiB", checks, failures,
        static_cast<unsigned>(wiiu_malloc_in_use()) / 1024);
    closeResults(summary);
    logLine("%s", summary);

    // The engine stops as soon as the checks are done, so closing the app waits on nothing of it.
    engineBeat("shutdown");
    logLine("shutting the engine down");
    double stopStart = nowMs();
    Biscotti::shutdown();
    watchEngine(false);
    fsync(fileno(stderr));
    logLine("engine shut down in %.1f ms, HOME closes the app", nowMs() - stopStart);
    engineDone = true;
    return 0;
}

} // namespace

} // namespace browsertest

using namespace browsertest;

// Every RELEASE_ASSERT and CRASH() in WebKit ends in abort(), and so does libstdc++'s terminate, but
// wut's abort only puts "Abort called" on the screen. The link wraps abort (-Wl,--wrap=abort) so the
// call stack gets into results.txt first. The addresses are where the loader put the RPX, and the
// __wrap_abort one lines them up with the ELF.
extern "C" [[noreturn]] void __real_abort();
extern "C" [[noreturn]] void __wrap_abort()
{
    // No locks and no allocation: the abort can come from a failed allocation.
    FILE* file = resultsFile;
    OSReport("browsertest: abort called from %p, __wrap_abort at %p\n", __builtin_return_address(0), reinterpret_cast<void*>(&__wrap_abort));
    if (file)
        fprintf(file, "abort called from %p, __wrap_abort at %p\n", __builtin_return_address(0), reinterpret_cast<void*>(&__wrap_abort));
    OSThread* thread = OSGetCurrentThread();
    auto low = reinterpret_cast<uintptr_t>(thread->stackEnd);
    auto high = reinterpret_cast<uintptr_t>(thread->stackStart);
    // A frame starts with the caller's stack pointer, and a function saves its return address one
    // word into its caller's frame.
    auto* frame = static_cast<uintptr_t*>(__builtin_frame_address(0));
    for (unsigned depth = 0; depth < 64; ++depth) {
        uintptr_t next = frame[0];
        if (next <= reinterpret_cast<uintptr_t>(frame) || next < low || next + 8 > high)
            break;
        frame = reinterpret_cast<uintptr_t*>(next);
        OSReport("browsertest:   from %08x\n", static_cast<unsigned>(frame[1]));
        if (file)
            fprintf(file, "  from %08x\n", static_cast<unsigned>(frame[1]));
    }
    if (file)
        fflush(file);
    __real_abort();
}

int main(int, char**)
{
    WHBProcInit();
    WHBLogConsoleInit();
    WHBLogConsoleSetColor(0x20104000);
    // The engine's account of icons, failed loads and the script time limit, in the system log.
    setenv("WEBKIT_BROWSING_LOG", "1", 0);

    mkdir(kDir, 0777);
    resultsFile = fopen((std::string(kDir) + "/results.txt").c_str(), "w");
    // libstdc++'s terminate says what was thrown on stderr, and WebKit logs there too.
    if (freopen((std::string(kDir) + "/stderr.txt").c_str(), "w", stderr))
        setvbuf(stderr, nullptr, _IONBF, 0);
    logLine("browsertest, malloc in use %u KiB", static_cast<unsigned>(wiiu_malloc_in_use()) / 1024);
    readEnvironment();
    OSSetThreadName(OSGetCurrentThread(), "main");
    startWatchdog(kDir);
    // In the background the main loop waits in ProcUI, which is no hang.
    ProcUIRegisterCallback(PROCUI_CALLBACK_RELEASE, [](void*) -> uint32_t { watchMain(false); return 0; }, nullptr, 50);
    ProcUIRegisterCallback(PROCUI_CALLBACK_ACQUIRE, [](void*) -> uint32_t { watchMain(true); return 0; }, nullptr, 50);

    static OSThread thread;
    void* stack = memalign(16, kStackSize);
    bool started = stack && OSCreateThread(&thread, runEngine, 0, nullptr, static_cast<uint8_t*>(stack) + kStackSize, kStackSize, 17, OS_THREAD_ATTRIB_AFFINITY_CPU1);
    if (started) {
        OSSetThreadName(&thread, "engine");
        OSResumeThread(&thread);
    } else
        logLine("couldn't start the engine thread");

    unsigned ticks = 0;
    while (WHBProcIsRunning()) {
        mainBeat();
        std::deque<std::string> lines;
        {
            std::lock_guard<std::mutex> locker(screenLock);
            lines.swap(screenLines);
        }
        for (auto& line : lines)
            WHBLogPrint(line.c_str());
        // Once a second anyway, to put the log back after HOME.
        bool second = !(++ticks % 20);
        if (!lines.empty() || second)
            WHBLogConsoleDraw();
        OSSleepTicks(OSMillisecondsToTicks(50));
    }

    // The engine is done by now unless a check was still going, and then it gets five seconds. A
    // thread that's stuck stays behind rather than keep the app from closing.
    quitting = true;
    for (int tenth = 0; started && !engineDone && tenth < 50; ++tenth)
        OSSleepTicks(OSMillisecondsToTicks(100));
    if (started && engineDone)
        OSJoinThread(&thread, nullptr);
    else if (started)
        OSReport("browsertest: the engine thread didn't finish, closing without it\n");
    stopWatchdog();
    if ((!started || engineDone) && resultsFile)
        fclose(resultsFile);
    WHBLogConsoleFree();
    WHBProcShutdown();
    return 0;
}
