// webtest: the engine on the console. It loads one page, puts it on the TV through GX2 and logs how
// long the load, layouts and paints take to sd:/wiiu/webtest/results.txt. Every line also goes out
// through OSReport, so the system log has it too, and the page's console lines after its first 20
// go only there.
//
// The page comes from the first line of sd:/wiiu/webtest/start.txt, or sd:/wiiu/webtest/index.html
// without it, and JavaScriptCore options from sd:/wiiu/webtest/jsc.txt, one name=value to a line.
// sd:/wiiu/webtest/env.txt sets environment variables, HOST_MAP there and sd:/wiiu/webtest/hosts.txt
// send names to other addresses, and sd:/wiiu/webtest/profile.txt turns on the profiler for the
// engine thread. The wuhb's content folder can hold its own env.txt, jsc.txt, start.txt and hosts.txt
// as defaults under the SD's, so a run needs no files written to the SD. Root certificates given as EXTRA_ROOTS at build time ship as extra-roots.crt and
// join the engine's own.
// On the GamePad the D-pad and left stick send arrow keys, A Enter, B Escape, ZL and ZR page up and
// down, + play/pause, L and R rewind and fast forward, Y search and X home, the keys Starshot
// expects from this engine; touching the GamePad's screen clicks the page where the TV shows it.
// The main thread reads the GamePad at every frame and hands each press, release and touch to the
// engine thread in order, so one made while the engine is busy arrives late but arrives.
// The GamePad shows the log, or the TV's picture with "mirror" in sd:/wiiu/webtest/gamepad.txt. A
// text field that takes focus brings up the system keyboard on the GamePad, which has the GamePad's
// input until it closes. OK types the text into the field and presses Enter, and A on a focused
// field brings the keyboard back.
//
// Pages from the start page's origin get window.wiiu.player, played by the console's own decoders
// (PagePlayer.h) under the box the page leaves see-through for video. With "standin" in
// sd:/wiiu/webtest/player.txt a stand-in that plays nothing (standin.h) takes its place, and
// its state shows as a color in that box: gray loading or buffering, blue ready or paused, green
// playing, amber playing an ad, red failed. "fail <status>" there brings the stand-in too, with
// every load failing with that HTTP status, and so does "ad <at> <seconds> [<ads>]", with an ad
// break in every live load. "dump" there has the player write the first units its video decoder gets
// to sd:/wiiu/webtest/units.bin, which playertest replays.
//
// With "composite" in sd:/wiiu/webtest/compositing.txt the page is composited on the GPU
// (View::setCompositing) in place of painted into the screen's page buffer, and the screen takes
// it as a texture through a ComposedPage. The first five frames' lines split their time into the
// update, painting the layers and drawing them, with what got painted and the layers drawn, and
// every 10 s a line gives the frames composited, each part's average, the longest paint, what got
// painted in all, the last frame's layers and the GPU memory compositing holds, and another the
// slowest paint's layers: how many painted, how many of those whole or new or resized, and the
// biggest single paint. "composite scroll" there scrolls the page the same way each run. With
// WEBKIT_PAINT_SPLIT=1 or record in env.txt, a line after that takes the slowest paint apart, and a
// "paint split:" line gives the same parts summed over the 10 s. The first five frames' lines and a
// "composite, tiles:" line every 10 s say how the tiles went: painted straight into their textures
// (WEBKIT_PAINT_IN_PLACE) or through a buffer, and in the view, near it, or near it and left for a
// later composite (WEBKIT_PAINT_VISIBLE_FIRST). Both switches are on unless env.txt sets them to 0.
// A "paint threads:" line every 10 s says how the paint workers went (WEBKIT_PAINT_THREADS, auto
// unless env.txt sets 0, 1 or 2): the passes painted by the engine thread alone and with the
// workers, the pieces, the font lock's wait, the join's wait and the breaker.
//
// The engine runs on its own thread with an 8 MiB stack, since layout and script go deeper than the
// main thread's stack allows. It sits one priority below the main thread on the same core, and Cafe
// OS doesn't time-slice threads of the same priority, so the main thread still gets in to answer
// HOME and put a frame up at every vsync.
//
// When the engine's memory guard stops the page's script, webtest logs it and goes back to the menu
// through the normal exit.

#include "ComposedPage.h"
#include "BiscottiApp.h"
#include "BoundedWait.h"
#include "GamePadInput.h"
#include "GamePadPage.h"
#include "PageGestures.h"
#include "Screen.h"
#include "PagePlayer.h"
#include "Biscotti.h"
#include "BiscottiInternal.h"
#include "hostmap.h"
#include "standin.h"

#include <cairo.h>
#include <ft2build.h>
#include FT_FREETYPE_H

#include <coreinit/cache.h>
#include <coreinit/debug.h>
#include <coreinit/fastmutex.h>
#include <coreinit/memory.h>
#include <coreinit/memorymap.h>
#include <coreinit/mutex.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <proc_ui/procui.h>
#include <sysapp/launch.h>
#include <vpad/input.h>
#include <whb/proc.h>
#include <wiiucompat.h>

#include <algorithm>
#include <arpa/inet.h>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fcntl.h>
#include <malloc.h>
#include <memory>
#include <mutex>
#include <netinet/in.h>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

// No fs: in front: wut makes fs: the default device, and fontconfig and WebKit's path handling only
// take a path as absolute when it starts with a slash.
const char* const kDir = "/vol/external01/wiiu/webtest";
// The root certificates the build's EXTRA_ROOTS put in the app's content, when it named any.
const char* const kContentDir = "/vol/content";
const char* const kExtraRoots = "/vol/content/extra-roots.crt";
constexpr uint32_t kStackSize = 8 * 1024 * 1024;
// How many of the page's console lines go to results.txt. The rest go to the system log only,
// since results.txt keeps every line in memory until the SD card writer's next pass.
constexpr unsigned kConsoleLinesKept = 20;

std::mutex logLock;
// results.txt, which the SD card writer writes out every few seconds.
int resultsLog = -1;
std::deque<std::string> screenLines;

std::atomic<bool> quitting { false };
// Set on the engine thread when memory ran out; the main thread asks for the menu.
std::atomic<bool> outOfMemory { false };
// The lifecycle, made in main: the engine thread tells it when a page has loaded.
Biscotti::App* appLoop;

// What each thread is doing, for the watchdog: a step name and a count that goes up with every
// step. Only the owning thread writes them.
volatile uint32_t mainSteps;
volatile uint32_t engineSteps;
const char* volatile mainStep = "starting";
const char* volatile engineStep = "not started";
// Set once the watchdog has a report up, which the GamePad then shows in place of the log. Only the
// watchdog writes reportLines, a line at a time.
volatile bool watchdogOnScreen;
char reportLines[40][112];
volatile int reportCount;

void mainProgress(const char* step)
{
    mainStep = step;
    mainSteps = mainSteps + 1;
}

void engineProgress(const char* step)
{
    engineStep = step;
    engineSteps = engineSteps + 1;
}

double nowMs()
{
    return OSTicksToMicroseconds(OSGetSystemTime()) / 1000.0;
}

void logLine(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void logLine(const char* fmt, ...)
{
    char buffer[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);
    OSReport("webtest: %s\n", buffer);

    size_t length = strnlen(buffer, sizeof(buffer) - 1);
    buffer[length] = '\n';
    std::lock_guard<std::mutex> locker(logLock);
    wiiu_log_write(resultsLog, buffer, length + 1);
    buffer[length] = 0;
    // More than the GamePad's rows, since it wraps long lines onto rows of their own.
    screenLines.push_back(buffer);
    while (screenLines.size() > 24)
        screenLines.pop_front();
}

// The TV and the GamePad, through GX2 from the main thread. The engine thread paints the page
// straight into the screen's page buffer.
Present::Screen* display;
// The GamePad, read by the main thread at every frame and taken in order by the engine thread.
Present::GamePadInput* gamePad;
// Compositing's side: whether compositing.txt asks for it, whether the engine got it going, which
// the main thread waits for before the screen takes the page from composedPage, and the page.
bool compositingWanted = false;

// What WEBKIT_PAINT_SPLIT has the engine do with each tile's paint, read the way the engine reads it.
enum class PaintSplit { Off, Timed, Recorded };

PaintSplit readPaintSplit()
{
    const char* value = getenv("WEBKIT_PAINT_SPLIT");
    if (value && !strcmp(value, "record"))
        return PaintSplit::Recorded;
    if (value && !strcmp(value, "1"))
        return PaintSplit::Timed;
    return PaintSplit::Off;
}

// The way a composite's tiles went: painted in place or through a buffer, and in the view, near it,
// or near it and left waiting.
std::string tilePathsText(const Biscotti::View::CompositeCosts& costs)
{
    char text[128];
    snprintf(text, sizeof(text), "tiles %u in place, %u through a buffer, %u in view, %u near, %u waiting", costs.tilesInPlace,
        costs.tilesThroughBuffer, costs.tilesInView, costs.tilesNearView, costs.tilesWaiting);
    return text;
}

// Whether an engine switch that's on unless it's 0 is on, read the way the engine reads it.
bool switchOn(const char* name)
{
    const char* value = getenv(name);
    return !value || strcmp(value, "0");
}

// A composite's paint taken apart, in milliseconds: the buffers (clearing the rect, painting in
// place), the walk and paint or the record and replay with its glyph runs, the texture writes' wait,
// copy and flush, and what's left over. Then the way the tiles went.
std::string paintSplitText(const Biscotti::View::CompositeCosts& costs)
{
    double parts = costs.paintAlloc + costs.paintWalk + costs.paintRecord + costs.paintReplay + costs.uploadWait
        + costs.uploadCopy + costs.uploadFlush;
    char text[320];
    snprintf(text, sizeof(text), "alloc %.1f, walk %.1f, record %.1f, replay %.1f (glyphs %.1f), upload wait %.1f, "
        "copy %.1f, flush %.1f, rest %.1f ms, %u operations, %s", costs.paintAlloc, costs.paintWalk, costs.paintRecord,
        costs.paintReplay, costs.paintGlyphs, costs.uploadWait, costs.uploadCopy, costs.uploadFlush, costs.paint - parts,
        costs.paintOperations, tilePathsText(costs).c_str());
    return text;
}
std::atomic<bool> compositing { false };
// "scroll" after "composite": 12 s after the first frame the page gets Down 12 times, 700 ms
// apart, then Up 12 times, so each run scrolls the same way.
bool scriptedScroll = false;
Present::ComposedPage composedPage;
// The GamePad shows the page the way the TV does, or the log over no page at all.
bool gamePadMirrors = false;
int pageWidth = 1280;
int pageHeight = 720;

// The page's player's pictures. The engine thread makes the player once the engine is up and ends
// it before the engine goes, since the engine sets up the network and audio the player uses. The
// main thread hands this to the screen for the video box. Null with the stand-in.
std::atomic<Present::VideoSource*> playerVideo { nullptr };

// The stand-in player's state as the color under the page's see-through box.
uint32_t standInColor(const Biscotti::Player::Status& status)
{
    using State = Biscotti::Player::State;
    if (status.ad.active && status.state == State::Playing)
        return 0x6f5a1f;
    switch (status.state) {
    case State::Loading:
    case State::Buffering:
    case State::Ended:
        return 0x2a2a2a;
    case State::Ready:
    case State::Paused:
        return 0x1f3a5f;
    case State::Playing:
        return 0x2d5f2d;
    case State::Error:
        return 0x5f1f1f;
    case State::Idle:
        break;
    }
    return 0;
}

// Text on the GamePad's image in the console's own font, through FreeType with a library and face
// of its own, so it never touches the engine's. Glyphs get rendered once and kept.
class LogImage {
public:
    static constexpr int kWidth = 854;
    static constexpr int kHeight = 480;
    static constexpr int kMargin = 6;
    static constexpr int kLineHeight = 20;

    bool init()
    {
        void* font = nullptr;
        uint32_t size = 0;
        if (!OSGetSharedData(OS_SHAREDDATATYPE_FONT_STANDARD, 0, &font, &size) || !font || !size)
            return false;
        if (FT_Init_FreeType(&m_library))
            return false;
        if (FT_New_Memory_Face(m_library, static_cast<const FT_Byte*>(font), size, 0, &m_face))
            return false;
        FT_Set_Pixel_Sizes(m_face, 0, 16);
        return true;
    }

    // The lines that fit, the latest ones, each wrapped at the image's width, then status on the
    // bottom row. Colors are 0xRRGGBB.
    void draw(uint32_t* pixels, int stride, const std::vector<std::string>& lines, const char* status, uint32_t background)
    {
        int rows = (kHeight - 2 * kMargin) / kLineHeight - 1;
        std::vector<std::u32string> wrapped;
        for (auto& line : lines) {
            auto parts = wrap(decode(line));
            wrapped.insert(wrapped.end(), parts.begin(), parts.end());
        }
        size_t first = wrapped.size() > static_cast<size_t>(rows) ? wrapped.size() - rows : 0;
        uint32_t fill = 0xff000000 | background;
        for (int y = 0; y < kHeight; ++y) {
            auto* row = reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(pixels) + y * stride);
            std::fill(row, row + kWidth, fill);
        }
        int baseline = kMargin + kLineHeight - 5;
        for (size_t index = first; index < wrapped.size(); ++index, baseline += kLineHeight)
            drawText(pixels, stride, wrapped[index], baseline, background);
        drawText(pixels, stride, decode(status), kMargin + (rows + 1) * kLineHeight - 5, background);
    }

private:
    struct Glyph {
        int left { 0 };
        int top { 0 };
        int width { 0 };
        int height { 0 };
        int advance { 0 };
        std::vector<uint8_t> coverage;
    };

    static std::u32string decode(const std::string& text)
    {
        std::u32string out;
        for (size_t index = 0; index < text.size();) {
            auto byte = static_cast<unsigned char>(text[index]);
            int extra = byte >= 0xf0 ? 3 : byte >= 0xe0 ? 2 : byte >= 0xc0 ? 1 : 0;
            char32_t code = extra ? byte & (0x3f >> extra) : byte;
            if (index + extra >= text.size() && extra) {
                out.push_back(U'?');
                break;
            }
            for (int more = 1; more <= extra; ++more)
                code = (code << 6) | (static_cast<unsigned char>(text[index + more]) & 0x3f);
            out.push_back(code);
            index += extra + 1;
        }
        return out;
    }

    const Glyph& glyph(char32_t code)
    {
        auto found = m_glyphs.find(code);
        if (found != m_glyphs.end())
            return found->second;
        Glyph& glyph = m_glyphs[code];
        if (!FT_Load_Char(m_face, code, FT_LOAD_RENDER)) {
            auto* slot = m_face->glyph;
            glyph.left = slot->bitmap_left;
            glyph.top = slot->bitmap_top;
            glyph.width = slot->bitmap.width;
            glyph.height = slot->bitmap.rows;
            glyph.advance = slot->advance.x >> 6;
            glyph.coverage.resize(glyph.width * glyph.height);
            for (int y = 0; y < glyph.height; ++y)
                memcpy(glyph.coverage.data() + y * glyph.width, slot->bitmap.buffer + y * slot->bitmap.pitch, glyph.width);
        }
        return glyph;
    }

    std::vector<std::u32string> wrap(const std::u32string& text)
    {
        std::vector<std::u32string> parts(1);
        int x = 0;
        for (char32_t code : text) {
            int advance = glyph(code).advance;
            if (x + advance > kWidth - 2 * kMargin && !parts.back().empty()) {
                parts.emplace_back();
                x = 0;
            }
            parts.back().push_back(code);
            x += advance;
        }
        return parts;
    }

    void drawText(uint32_t* pixels, int stride, const std::u32string& text, int baseline, uint32_t background)
    {
        int x = kMargin;
        for (char32_t code : text) {
            auto& shape = glyph(code);
            for (int y = 0; y < shape.height; ++y) {
                int row = baseline - shape.top + y;
                if (row < 0 || row >= kHeight)
                    continue;
                auto* line = reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(pixels) + row * stride);
                for (int column = 0; column < shape.width; ++column) {
                    int at = x + shape.left + column;
                    uint32_t cover = shape.coverage[y * shape.width + column];
                    if (!cover || at < 0 || at >= kWidth)
                        continue;
                    // White text over the background by the glyph's coverage.
                    uint32_t mixed = 0xff000000;
                    for (int shift = 0; shift <= 16; shift += 8) {
                        uint32_t under = (background >> shift) & 0xff;
                        mixed |= (under + ((255 - under) * cover + 127) / 255) << shift;
                    }
                    line[at] = mixed;
                }
            }
            x += shape.advance;
        }
    }

    FT_Library m_library { nullptr };
    FT_Face m_face { nullptr };
    std::unordered_map<char32_t, Glyph> m_glyphs;
};

LogImage logImage;
bool logImageReady;

// The engine thread's view of text fields: whether one has focus, and whether OK on its
// keyboard also sends Enter.
bool fieldFocused;
bool fieldEnterOnOk;

// The log on the GamePad when it doesn't mirror the TV, and under it how long the app has been up, so
// a slow step and a hang look different. Once the watchdog has a report, the report instead, read
// without the log's lock. The log's lock is only tried, so a thread stuck holding it costs a redraw
// and never stops them.
void drawLog(unsigned seconds)
{
    if (!display || gamePadMirrors || !logImageReady)
        return;
    std::vector<std::string> lines;
    uint32_t background = 0x201040;
    if (watchdogOnScreen) {
        for (int row = 0; row < reportCount; ++row)
            lines.push_back(reportLines[row]);
        background = 0x400000;
    } else {
        std::unique_lock<std::mutex> locker(logLock, std::try_to_lock);
        if (!locker.owns_lock())
            return;
        lines.assign(screenLines.begin(), screenLines.end());
    }
    char status[32];
    snprintf(status, sizeof(status), "%u s", seconds);
    display->lockOverlay(false);
    logImage.draw(display->overlayPixels(false), display->overlayStride(false), lines, status, background);
    display->unlockOverlay(false, { 0, 0, LogImage::kWidth, LogImage::kHeight });
}

// A watchdog on core 0, away from everything else. When the main loop or the engine loop stops for
// three seconds, it puts every thread's state and call stack on both screens and in the system log,
// then checks whether the SD card still answers and saves the same report to watchdog.txt. The
// screens come first because a file system that stopped answering would stop the report too. It
// takes no locks of the app's and allocates nothing, since the stuck thread may hold the heap or
// the log.
FILE* watchdogFile;
char watchdogBuffer[4096];

void reportLine(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void reportLine(const char* fmt, ...)
{
    int row = reportCount;
    if (row >= 40)
        return;
    va_list args;
    va_start(args, fmt);
    vsnprintf(reportLines[row], sizeof(reportLines[0]), fmt, args);
    va_end(args);
    // Counted once the line is whole, since the log's thread may be drawing the report meanwhile.
    reportCount = row + 1;
    OSReport("webtest watchdog: %s\n", reportLines[row]);
}

extern "C" void __syscall_malloc_lock(void*);

// wut keeps malloc's spinlock to itself, but __syscall_malloc_lock starts by loading its address
// with lis and addi, so the address comes out of those two instructions. wut's sync lock is the
// next one along. A spinlock's first word is the thread that holds it.
uint32_t wutSpinLockOwner(int which)
{
    auto* code = reinterpret_cast<const uint32_t*>(reinterpret_cast<uintptr_t>(&__syscall_malloc_lock));
    if ((code[0] >> 26) != 15 || (code[1] >> 26) != 14)
        return 0xffffffff;
    uintptr_t address = (code[0] << 16) + static_cast<int16_t>(code[1] & 0xffff);
    return *reinterpret_cast<const volatile uint32_t*>(address + which * 16);
}

// The walks below read other threads' stacks while those threads may be running on another core
// and changing them, so any word they read can be anything, and a bad read takes the console down.
// Every address gets checked against the stack's bounds before it's read, without adding to it,
// since the sum can wrap past zero, and the first one that fails ends the walk.

// Whether low to high is a stack the walks can read: 8-byte aligned, the right way round and
// mapped.
bool walkableStack(uintptr_t low, uintptr_t high)
{
    return low && !(low & 7) && high > low && high - low >= 16 && OSIsAddressValid(low) && OSIsAddressValid(high - 4);
}

// Whether thread is a thread Cafe OS made, and not a stale link: aligned, mapped and tagged.
bool realThread(const OSThread* thread)
{
    auto address = reinterpret_cast<uintptr_t>(thread);
    return address && !(address & 3) && OSIsAddressValid(address) && OSIsAddressValid(address + sizeof(OSThread) - 1)
        && thread->tag == OS_THREAD_TAG;
}

// A running thread's saved stack pointer is from its last switch, and the frames it has made
// since sit below it. This finds the lowest spot below it whose chain of frames climbs back up to
// it; frames left over from calls that already returned can look the same, so it's a guess. saved
// has to be 8-byte aligned and inside the stack that starts at low.
uintptr_t findLiveFrame(uintptr_t saved, uintptr_t low)
{
    uintptr_t from = saved - low > 32 * 1024 ? saved - 32 * 1024 : low;
    for (uintptr_t candidate = from; candidate < saved; candidate += 8) {
        uintptr_t frame = candidate;
        for (int hops = 0; hops < 64 && frame < saved; ++hops) {
            uintptr_t next = *reinterpret_cast<const uint32_t*>(frame);
            if (next <= frame || next > saved || (next & 7))
                break;
            frame = next;
        }
        if (frame == saved)
            return candidate;
    }
    return 0;
}

// Each link is 8-byte aligned, above the one before and inside the stack with room for the return
// address one word in, or the walk stops there. low and high have to pass walkableStack.
void reportChain(const char* label, uintptr_t frame, uintptr_t low, uintptr_t high)
{
    char chain[112];
    size_t used = snprintf(chain, sizeof(chain), "  %s", label);
    for (int depth = 0; depth < 10 && used < sizeof(chain); ++depth) {
        if (frame < low || frame > high - 8 || (frame & 7))
            break;
        uintptr_t next = *reinterpret_cast<const uint32_t*>(frame);
        if (next <= frame || next > high - 8 || (next & 7))
            break;
        used += snprintf(chain + used, sizeof(chain) - used, " %08x", static_cast<unsigned>(reinterpret_cast<const uint32_t*>(next)[1]));
        frame = next;
    }
    reportLine("%s", chain);
}

void reportThreads()
{
    OSThread* thread = OSGetCurrentThread();
    for (int guard = 0; realThread(thread->activeLink.prev) && guard < 64; ++guard)
        thread = thread->activeLink.prev;
    for (int count = 0; realThread(thread) && count < 64; ++count, thread = thread->activeLink.next) {
        const char* name = thread->name && OSIsAddressValid(reinterpret_cast<uintptr_t>(thread->name)) ? thread->name : "(no name)";
        // Cafe OS's own threads only wait for work, and the screen has no room for them.
        if (name[0] == '{' || !strcmp(name, "Alarm Thread") || !strcmp(name, "Callback Thread"))
            continue;
        auto& context = thread->context;
        reportLine("%s %08x: state %d, priority %d, pc %08x, lr %08x, queue %08x, mutex %08x", name,
            static_cast<unsigned>(reinterpret_cast<uintptr_t>(thread)), thread->state,
            static_cast<int>(thread->priority), static_cast<unsigned>(context.srr0), static_cast<unsigned>(context.lr),
            static_cast<unsigned>(reinterpret_cast<uintptr_t>(thread->queue)), static_cast<unsigned>(reinterpret_cast<uintptr_t>(thread->mutex)));
        // A saved stack pointer starts a chain of frames, each holding the caller's return
        // address one word into the frame above it.
        auto low = reinterpret_cast<uintptr_t>(thread->stackEnd);
        auto high = reinterpret_cast<uintptr_t>(thread->stackStart);
        if (!walkableStack(low, high)) {
            reportLine("  stack %08x to %08x, not walked", static_cast<unsigned>(low), static_cast<unsigned>(high));
            continue;
        }
        uintptr_t saved = context.gpr[1];
        reportChain("saved", saved, low, high);
        bool savedInStack = saved >= low && saved <= high - 8 && !(saved & 7);
        if (savedInStack && thread->state == OS_THREAD_STATE_RUNNING && thread != OSGetCurrentThread()) {
            if (uintptr_t live = findLiveFrame(saved, low))
                reportChain("live?", live, low, high);
        }
    }
}

// The GamePad's log thread draws the report in the log's place from here on.
void showReport()
{
    watchdogOnScreen = true;
}

int runWatchdog(int, const char**)
{
    // newlib sets up a thread's state the first time it formats anything, and that allocates. A
    // stuck thread may be holding the heap by the time the watchdog reports, so it happens now.
    char warm[16];
    snprintf(warm, sizeof(warm), "%d", 1);

    uint32_t lastMain = mainSteps;
    uint32_t lastEngine = engineSteps;
    unsigned stillSeconds = 0;
    for (unsigned seconds = 1; !quitting; ++seconds) {
        // A second in tenths, so the app's exit doesn't wait on it.
        for (int tenth = 0; tenth < 10 && !quitting; ++tenth)
            OSSleepTicks(OSMillisecondsToTicks(100));
        if (quitting)
            break;
        uint32_t mainNow = mainSteps;
        uint32_t engineNow = engineSteps;
        bool moved = mainNow != lastMain && engineNow != lastEngine;
        lastMain = mainNow;
        lastEngine = engineNow;
        stillSeconds = moved ? 0 : stillSeconds + 1;
        // Once when something has been still for three seconds, then every fifteen.
        if (stillSeconds != 3 && !(stillSeconds > 3 && !(stillSeconds % 15)))
            continue;
        reportCount = 0;
        reportLine("watchdog at %u s: main at %s, engine at %s, still for %u s, runWatchdog at %08x", seconds, mainStep,
            engineStep, stillSeconds, static_cast<unsigned>(reinterpret_cast<uintptr_t>(&runWatchdog)));
        reportLine("malloc lock held by %08x, wut sync lock by %08x", static_cast<unsigned>(wutSpinLockOwner(0)),
            static_cast<unsigned>(wutSpinLockOwner(1)));
        reportThreads();
        showReport();

        struct stat info;
        bool answered = !stat(kDir, &info);
        reportLine("SD card: %s", answered ? "answers" : "stat failed");
        showReport();

        if (watchdogFile) {
            for (int row = 0; row < reportCount; ++row) {
                fputs(reportLines[row], watchdogFile);
                fputc('\n', watchdogFile);
            }
            fflush(watchdogFile);
            fsync(fileno(watchdogFile));
            reportLine("saved to watchdog.txt");
            showReport();
        }
    }
    return 0;
}

OSThread watchdogThread;
bool watchdogStarted;

void startWatchdog()
{
    watchdogFile = fopen((std::string(kDir) + "/watchdog.txt").c_str(), "w");
    if (watchdogFile) {
        setvbuf(watchdogFile, watchdogBuffer, _IOFBF, sizeof(watchdogBuffer));
        // The first write sets up the file's lock and buffer while nothing is stuck yet.
        fputs("watchdog up\n", watchdogFile);
        fflush(watchdogFile);
    }
    alignas(16) static uint8_t stack[64 * 1024];
    int core = 0, priority = 1;
    wiiu_thread_place("WATCHDOG", &core, &priority);
    if (OSCreateThread(&watchdogThread, runWatchdog, 0, nullptr, stack + sizeof(stack), sizeof(stack), priority,
            static_cast<OSThreadAttributes>(wiiu_thread_affinity(core)))) {
        OSSetThreadName(&watchdogThread, "watchdog");
        OSResumeThread(&watchdogThread);
        watchdogStarted = true;
    }
}

// The GamePad's log, drawn once a second from a thread of its own on core 0, under the player's
// audio feed and stream threads there, and off core 2, which decode has while video plays. Drawing
// it is CPU work on the whole 854x480 image, which on core 1 would come out of the page's time. A frame skips the image while it's locked, so the drawing
// never holds a frame up. Every 10 s it has the SD card writer sync stderr, which WebKit writes
// unbuffered but never syncs.
OSThread logThread;
bool logThreadStarted;

int runLogThread(int, const char**)
{
    double start = nowMs();
    for (unsigned second = 0; !quitting; ++second) {
        drawLog(static_cast<unsigned>((nowMs() - start) / 1000));
        if (!(second % 10))
            wiiu_writer_call([](void*) { fsync(fileno(stderr)); }, nullptr);
        // A second in tenths, so the app's exit doesn't wait on it.
        for (int tenth = 0; tenth < 10 && !quitting; ++tenth)
            OSSleepTicks(OSMillisecondsToTicks(100));
    }
    return 0;
}

void startLogThread()
{
    alignas(16) static uint8_t stack[128 * 1024];
    int core = 0, priority = 25;
    wiiu_thread_place("GAMEPAD_LOG", &core, &priority);
    if (OSCreateThread(&logThread, runLogThread, 0, nullptr, stack + sizeof(stack), sizeof(stack), priority,
            static_cast<OSThreadAttributes>(wiiu_thread_affinity(core)))) {
        OSSetThreadName(&logThread, "GamePad log");
        OSResumeThread(&logThread);
        logThreadStarted = true;
    }
}

// The PowerPC ABI has a called function keep cr2 to cr4, and GCC holds conditions there across
// calls. Each check sets them to a known pattern, calls one function and reads them back.
uint32_t conditionFieldsAcross(void (*call)())
{
    uint32_t fields;
    asm volatile(
        "lis %0, 0x0056\n\t"
        "ori %0, %0, 0x7000\n\t"
        "mtcrf 0x38, %0\n\t"
        "mtctr %1\n\t"
        "bctrl\n\t"
        "mfcr %0"
        : "=&r"(fields)
        : "r"(call)
        : "r0", "r3", "r4", "r5", "r6", "r7", "r8", "r9", "r10", "r11", "r12",
          "fr0", "fr1", "fr2", "fr3", "fr4", "fr5", "fr6", "fr7", "fr8", "fr9", "fr10", "fr11", "fr12", "fr13",
          "ctr", "lr", "xer", "cr0", "cr1", "cr2", "cr3", "cr4", "cr5", "cr6", "cr7", "memory");
    return fields & 0x00fff000;
}

OSFastMutex checkFastMutex;
OSMutex checkMutex;
std::mutex checkStdMutex;
alignas(64) uint8_t checkLine[64];

void checkConditionFields()
{
    OSFastMutex_Init(&checkFastMutex, "cr check");
    OSInitMutex(&checkMutex);
    struct Check {
        const char* name;
        void (*call)();
    };
    static const Check checks[] = {
        { "nothing", [] { } },
        { "OSGetSystemTime", [] { (void)OSGetSystemTime(); } },
        { "OSFastMutex", [] { OSFastMutex_Lock(&checkFastMutex); OSFastMutex_Unlock(&checkFastMutex); } },
        { "OSMutex", [] { OSLockMutex(&checkMutex); OSUnlockMutex(&checkMutex); } },
        { "OSGetThreadSpecific", [] { (void)OSGetThreadSpecific(OS_THREAD_SPECIFIC_13); } },
        { "malloc", [] { free(malloc(64)); } },
        { "std::mutex", [] { checkStdMutex.lock(); checkStdMutex.unlock(); } },
        { "DCFlushRange", [] { DCFlushRange(checkLine, sizeof(checkLine)); } },
        { "OSSleepTicks", [] { OSSleepTicks(OSMicrosecondsToTicks(200)); } },
        { "OSYieldThread", [] { OSYieldThread(); } },
    };
    std::string kept;
    for (auto& check : checks) {
        uint32_t fields = conditionFieldsAcross(check.call);
        if (fields == 0x00567000)
            kept += std::string(kept.empty() ? "" : ", ") + check.name;
        else
            logLine("cr2-4 across %s: 00567000 became %08x", check.name, static_cast<unsigned>(fields));
    }
    logLine("cr2-4 kept across %s", kept.c_str());
}

// A value up to a # after a space or tab, which starts a comment, with the blanks before it cut.
std::string withoutComment(std::string value)
{
    for (size_t at = 1; at < value.size(); ++at) {
        if (value[at] == '#' && (value[at - 1] == ' ' || value[at - 1] == '\t')) {
            value.resize(at);
            break;
        }
    }
    while (!value.empty() && (value.back() == ' ' || value.back() == '\t'))
        value.pop_back();
    return value;
}

// The name=value lines of one file, prefix in front of each name, in file order.
std::vector<std::pair<std::string, std::string>> readEnvironmentLines(const std::string& path, const char* prefix)
{
    std::vector<std::pair<std::string, std::string>> lines;
    FILE* file = fopen(path.c_str(), "r");
    if (!file)
        return lines;
    std::string pending;
    char chunk[256];
    while (fgets(chunk, sizeof(chunk), file)) {
        // A line longer than the buffer comes in more than one piece.
        pending += chunk;
        if (pending.back() != '\n' && !feof(file))
            continue;
        auto text = std::exchange(pending, { });
        while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' '))
            text.pop_back();
        auto equals = text.find('=');
        if (text.empty() || text[0] == '#' || equals == std::string::npos)
            continue;
        lines.emplace_back(prefix + text.substr(0, equals), withoutComment(text.substr(equals + 1)));
    }
    fclose(file);
    return lines;
}

// The log text of one env.txt line, with a secret's value replaced by its length.
std::string loggedEnvLine(const std::string& name, const std::string& value)
{
    std::vector<char> text(name.size() + value.size() + 32);
    wiiu_env_logged(name.c_str(), value.c_str(), text.data(), text.size());
    return text.data();
}

// Each name=value line in the file becomes an environment variable, with prefix in front of its
// name. In sd:/wiiu/webtest/jsc.txt they're JSC_name, which JavaScriptCore reads as options when it
// starts, gcMaxHeapSize=67108864 for example, and the engine's own settings only fill in what's
// missing. sd:/wiiu/webtest/env.txt takes names as they are, WEBKIT_CURL_VERBOSE=1 for one. A file
// of the same name in the wuhb's content folder goes first and sets defaults: the SD's wins on a
// name both have, and the log marks the content lines.
void readEnvironment(const char* fileName, const char* prefix)
{
    auto fromSD = readEnvironmentLines(std::string(kDir) + "/" + fileName, prefix);
    for (auto& [name, value] : readEnvironmentLines(std::string(kContentDir) + "/" + fileName, prefix)) {
        bool overridden = false;
        for (auto& entry : fromSD)
            overridden = overridden || entry.first == name;
        if (!overridden)
            setenv(name.c_str(), value.c_str(), 1);
        logLine("%s (content%s)", loggedEnvLine(name, value).c_str(), overridden ? ", overridden by the SD" : "");
    }
    for (auto& [name, value] : fromSD) {
        setenv(name.c_str(), value.c_str(), 1);
        logLine("%s", loggedEnvLine(name, value).c_str());
    }
}

// The "name address" lines of one file.
std::vector<std::pair<std::string, std::string>> readHostLines(const std::string& path)
{
    std::vector<std::pair<std::string, std::string>> lines;
    FILE* file = fopen(path.c_str(), "r");
    if (!file)
        return lines;
    char line[256];
    while (fgets(line, sizeof(line), file)) {
        char name[128];
        char address[64];
        if (line[0] == '#' || sscanf(line, "%127s %63s", name, address) != 2)
            continue;
        lines.emplace_back(name, address);
    }
    fclose(file);
    return lines;
}

// Each "name address" line in sd:/wiiu/webtest/hosts.txt sends that name's connections to the
// address, and so does one in the wuhb's content hosts.txt unless the SD's has the same name.
// Returns the addresses.
std::vector<std::string> readHosts()
{
    std::vector<std::string> addresses;
    auto fromSD = readHostLines(std::string(kDir) + "/hosts.txt");
    for (auto& [name, address] : readHostLines(std::string(kContentDir) + "/hosts.txt")) {
        bool overridden = false;
        for (auto& entry : fromSD)
            overridden = overridden || entry.first == name;
        if (!overridden) {
            Biscotti::mapHost(name.c_str(), address.c_str());
            addresses.push_back(address);
        }
        logLine("%s goes to %s (content%s)", name.c_str(), address.c_str(), overridden ? ", overridden by the SD" : "");
    }
    for (auto& [name, address] : fromSD) {
        Biscotti::mapHost(name.c_str(), address.c_str());
        addresses.push_back(address);
        logLine("%s goes to %s", name.c_str(), address.c_str());
    }
    return addresses;
}

// A plain TCP connect to address, made the way curl makes one: non-blocking, then a wait until the
// socket can be written and a look at SO_ERROR. Then once more, blocking.
void checkConnect(const std::string& address, int port)
{
    sockaddr_in to { };
    to.sin_family = AF_INET;
    to.sin_port = htons(port);
    if (!inet_aton(address.c_str(), &to.sin_addr)) {
        logLine("connect check: %s isn't an address", address.c_str());
        return;
    }
    int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd < 0) {
        logLine("connect check: socket failed, errno %d", errno);
        return;
    }
    int flags = fcntl(fd, F_GETFL, 0);
    int set = fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    errno = 0;
    double start = nowMs();
    int connected = connect(fd, reinterpret_cast<sockaddr*>(&to), sizeof(to));
    int connectError = errno;
    pollfd writable { fd, POLLOUT, 0 };
    int ready = connected ? poll(&writable, 1, 3000) : 1;
    int socketError = -1;
    socklen_t length = sizeof(socketError);
    int got = getsockopt(fd, SOL_SOCKET, SO_ERROR, &socketError, &length);
    logLine("connect check, non-blocking %s:%d: F_GETFL %d, F_SETFL %d, connect %d errno %d %s, poll %d revents %x, SO_ERROR %d (%d), %.1f ms",
        address.c_str(), port, flags, set, connected, connectError, strerror(connectError), ready, writable.revents, socketError, got,
        nowMs() - start);
    close(fd);

    fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    errno = 0;
    start = nowMs();
    connected = connect(fd, reinterpret_cast<sockaddr*>(&to), sizeof(to));
    logLine("connect check, blocking: connect %d errno %d %s, %.1f ms", connected, errno, strerror(errno), nowMs() - start);
    close(fd);
}

// The first line of a file, without its line ending. Empty when there's no file or no text.
std::string firstLine(const std::string& path)
{
    std::string text;
    if (FILE* file = fopen(path.c_str(), "r")) {
        char line[1024];
        if (fgets(line, sizeof(line), file))
            text = line;
        fclose(file);
    }
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
        text.pop_back();
    return text;
}

// start.txt on the SD, else the wuhb's content start.txt, else index.html on the SD.
std::string startURL()
{
    static bool logged = false;
    auto url = firstLine(std::string(kDir) + "/start.txt");
    if (url.empty()) {
        url = firstLine(std::string(kContentDir) + "/start.txt");
        if (!url.empty() && !logged)
            logLine("start.txt gives %s (content)", url.c_str());
    }
    logged = true;
    return url.empty() ? std::string("file://") + kDir + "/index.html" : url;
}

// scheme://host[:port] of an http or https URL, the way the engine writes a page's origin. Empty
// for anything else, so a file:// page gets no player.
std::string originOf(const std::string& url)
{
    auto scheme = url.find("://");
    if (scheme == std::string::npos || (url.compare(0, scheme, "http") && url.compare(0, scheme, "https")))
        return { };
    auto path = url.find('/', scheme + 3);
    return path == std::string::npos ? url : url.substr(0, path);
}

// HOST_MAP from env.txt goes to mapHost, and extra-roots.crt, when the app has one, to
// addTrustRoots. One line says what went in and where the start page's host goes, and nothing
// when neither is there. Returns the addresses HOST_MAP sends names to.
std::vector<std::string> applyHostsAndRoots()
{
    const char* value = getenv("HOST_MAP");
    auto map = webtest::parseHostMap(value ? value : "");
    std::vector<std::string> addresses;
    std::string pairs;
    for (auto& [name, address] : map) {
        Biscotti::mapHost(name, address);
        addresses.push_back(address);
        pairs += (pairs.empty() ? "" : ", ") + name + " to " + address;
    }
    std::string roots = access(kExtraRoots, R_OK) ? "" : Biscotti::addTrustRoots(kExtraRoots);
    if (map.empty() && roots.empty())
        return addresses;
    auto origin = originOf(startURL());
    auto host = origin.empty() ? origin : origin.substr(origin.find("://") + 3);
    host = host.substr(0, host.find(':'));
    auto start = webtest::mappedAddress(map, host);
    logLine("HOST_MAP %s%s; extra roots %s", pairs.empty() ? "none" : pairs.c_str(),
        start.empty() ? "" : (", start page's host " + host + " goes to " + start).c_str(), roots.empty() ? "none" : roots.c_str());
    return addresses;
}

// The framework's default with the keys webtest has always sent over it: ZL and ZR page up and down,
// held ones going again, + and L and R the media keys, Y search and X home, nothing on - and the
// stick presses, and the left stick moving focus like the D-pad. The right stick scrolls.
Present::ControlsTable webtestControls()
{
    using namespace Present::PadButton;
    using Present::ButtonRow;
    using Present::findPadKey;
    Present::GamePadControls controls;
    controls.overrideRows({
        ButtonRow { ZL, "ZL", findPadKey("PageUp"), true },
        ButtonRow { ZR, "ZR", findPadKey("PageDown"), true },
        ButtonRow { Plus, "Plus", findPadKey("MediaPlayPause"), false },
        ButtonRow { L, "L", findPadKey("MediaRewind"), false },
        ButtonRow { R, "R", findPadKey("MediaFastForward"), false },
        ButtonRow { Y, "Y", findPadKey("BrowserSearch"), false },
        ButtonRow { X, "X", findPadKey("BrowserHome"), false },
        ButtonRow { Minus, "Minus", { }, false },
        ButtonRow { StickL, "LeftStickPress", { }, false },
        ButtonRow { StickR, "RightStickPress", { }, false },
    });
    controls.setStick(true, Present::StickUse::Arrows);
    return controls.table();
}

Present::GamePadPage gamePadPage(webtestControls());

std::vector<Present::GamePadEvent> gamePadEvents;
// A drag scrolls the page, a tap clicks it. Made once env.txt is read.
std::unique_ptr<Present::PageGestures<Biscotti::View>> gestures;

// What the GamePad did since the engine thread last looked, in order. A on a focused text field
// brings the keyboard back in place of Enter. Touches go through the gesture layer, from where the
// GamePad shows the page, or from the whole GamePad when only the TV shows it. A press that waited
// long says so in the system log, which costs the engine thread nothing, where results.txt would
// keep a line for each.
void applyInput(Biscotti::View& view)
{
    using Kind = Present::GamePadEvent::Kind;
    gamePadEvents.clear();
    if (gamePad)
        gamePad->take(gamePadEvents);
    int64_t now = OSGetSystemTime();
    int64_t longestWait = 0;
    unsigned presses = 0;
    for (auto& event : gamePadEvents) {
        if (event.kind == Kind::Press) {
            ++presses;
            longestWait = std::max<int64_t>(longestWait, now - event.time);
        }
        if (event.kind == Kind::TouchDown || event.kind == Kind::TouchMove || event.kind == Kind::TouchUp) {
            Present::Rect shown = display ? display->pageRect(false) : Present::Rect { };
            if (!shown.width || !shown.height)
                shown = { 0, 0, 854, 480 };
            gestures->apply(event, view, shown, pageWidth, pageHeight);
            continue;
        }
        if (event.kind == Kind::Press && event.button == VPAD_BUTTON_A && display && fieldFocused) {
            Biscotti::TextField field;
            if (view.focusedTextField(field)) {
                fieldEnterOnOk = field.enterOnOk;
                display->reopenKeyboard(field.value, field.placeholder, field.maxLength, field.password, false, "A");
                continue;
            }
        }
        gamePadPage.button(view, event);
    }
    if (gamePad)
        gamePadPage.sticks(view, *gamePad, OSTicksToMilliseconds(static_cast<double>(OSGetSystemTime())));
    if (longestWait > static_cast<int64_t>(OSMillisecondsToTicks(250))) {
        OSReport("webtest: input: %u presses, the oldest waited %lld ms\n", presses,
            static_cast<long long>(OSTicksToMilliseconds(longestWait)));
    }
    gestures->step(view, now);
}

// Draws a rounded see-through box and a line of text with Cairo alone, the libraries WebCore paints
// with, before WebKit gets to them: pixman, FreeType, HarfBuzz and fontconfig.
void checkCairo()
{
    double start = nowMs();
    engineProgress("cairo box");
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 480, 120);
    cairo_t* cr = cairo_create(surface);
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_paint(cr);
    // Through a group, the way WebCore's transparency layers go.
    cairo_push_group(cr);
    cairo_new_sub_path(cr);
    cairo_arc(cr, 452, 28, 12, -M_PI / 2, 0);
    cairo_arc(cr, 452, 92, 12, 0, M_PI / 2);
    cairo_arc(cr, 28, 92, 12, M_PI / 2, M_PI);
    cairo_arc(cr, 28, 28, 12, M_PI, 3 * M_PI / 2);
    cairo_close_path(cr);
    cairo_set_source_rgb(cr, 0.39, 0.25, 0.65);
    cairo_fill(cr);
    cairo_pop_group_to_source(cr);
    cairo_paint_with_alpha(cr, 0.8);

    engineProgress("cairo text");
    cairo_select_font_face(cr, "sans-serif", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 32);
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_move_to(cr, 24, 72);
    cairo_show_text(cr, "WebCore on the Wii U 0123456789");
    cairo_surface_flush(surface);

    // White text on the purple box: counts the pixels the text lit, so the log shows it landed.
    unsigned lit = 0;
    auto* data = cairo_image_surface_get_data(surface);
    int stride = cairo_image_surface_get_stride(surface);
    for (int y = 16; y < 104; ++y) {
        auto* row = reinterpret_cast<const uint32_t*>(data + y * stride);
        for (int x = 16; x < 464; ++x)
            lit += (row[x] & 0xff) > 0xc0;
    }
    cairo_status_t status = cairo_status(cr);
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    logLine("cairo check: %s, %u pixels of text, %.1f ms", cairo_status_to_string(status), lit, nowMs() - start);
}

int runEngine(int, const char**)
{
    engineProgress("initialize");
    // With sd:/wiiu/webtest/profile.txt there, even empty, the profiler follows this thread (the
    // library's, BiscottiProfile.h has the settings) and writes profile.bin next to it for
    // profile.py.
    auto& profile = appLoop->profile();
    profile.begin(&engineStep);
    auto finishProfile = [&] {
        if (!profile.active())
            return;
        engineProgress("profile");
        profile.finish();
    };

    readEnvironment("env.txt", "");
    readEnvironment("jsc.txt", "JSC_");
    if (gamePad)
        gamePad->useSwitches();
    Present::PageGestures<Biscotti::View>::Options gestureOptions;
    gestureOptions.log = [](const char* line) { logLine("%s", line); };
    gestures = std::make_unique<Present::PageGestures<Biscotti::View>>(Present::GestureSettings::fromEnvironment(), OSTimerClockSpeed / 1000.0, gestureOptions);
    auto paintSplit = readPaintSplit();
    double start = nowMs();
    Biscotti::initialize(std::string(kDir) + "/data", "/vol/content/resources", [](const std::string& line) {
        engineProgress("initialize");
        logLine("%s", line.c_str());
    });
    logLine("engine up in %.1f ms", nowMs() - start);
    // Its pages on the SD card read any origin, like an app's packaged ones.
    Biscotti::trustLocalFolder(kDir);
    Biscotti::setMemoryExhaustedHandler([] {
        if (!outOfMemory.exchange(true))
            logLine("webtest: out of memory, the page's script was stopped, going back to the menu");
    });
    if (compositingWanted) {
        compositing = display && Biscotti::startCompositing(Present::ComposedPage::engineGPU(*display));
        logLine(compositing ? "compositing on the GPU" : "compositing didn't start, painting instead");
        if (compositing)
            logLine("paint split %s", paintSplit == PaintSplit::Recorded ? "on, each tile recorded and then replayed"
                : paintSplit == PaintSplit::Timed ? "on, each tile's paint timed in parts" : "off");
        if (compositing)
            logLine("paint in place %s, visible tiles first %s", switchOn("WEBKIT_PAINT_IN_PLACE") ? "on" : "off",
                switchOn("WEBKIT_PAINT_VISIBLE_FIRST") ? "on" : "off");
        if (compositing) {
            const char* threads = getenv("WEBKIT_PAINT_THREADS");
            logLine("paint threads %s, breaker %s, verify %s", threads ? threads : "auto", switchOn("WEBKIT_PAINT_BREAKER") ? "on" : "off",
                getenv("WEBKIT_PAINT_VERIFY") && !strcmp(getenv("WEBKIT_PAINT_VERIFY"), "1") ? "on" : "off");
        }
    }
    auto addresses = applyHostsAndRoots();
    for (auto& address : readHosts())
        addresses.push_back(address);
    for (auto& address : addresses)
        checkConnect(address, 443);
    checkCairo();
    engineProgress("suspend check");
    Biscotti::checkThreadSuspend([](const std::string& line) { logLine("%s", line.c_str()); });

    double loadStart = 0;
    Biscotti::ViewClient client;
    client.titleChanged = [](const std::string& title) { logLine("title: %s", title.c_str()); };
    client.loadStarted = [&] {
        loadStart = nowMs();
        logLine("load started");
    };
    client.loadFinished = [&] {
        profile.mark("load finished");
        logLine("load finished in %.1f ms, malloc in use %u KiB", nowMs() - loadStart, static_cast<unsigned>(wiiu_malloc_in_use()) / 1024);
        appLoop->pageLoaded();
    };
    client.loadFailed = [](const std::string& url, const std::string& error) { logLine("load failed: %s %s", url.c_str(), error.c_str()); };
    client.consoleMessage = [](const std::string& source, unsigned line, const std::string& message) {
        static unsigned kept = 0;
        if (kept >= kConsoleLinesKept) {
            OSReport("webtest: console %s:%u %s\n", source.c_str(), line, message.c_str());
            return;
        }
        logLine("console %s:%u %s", source.c_str(), line, message.c_str());
        if (++kept == kConsoleLinesKept)
            logLine("the page's console goes to the system log only from here");
    };
    client.alert = [](const std::string& message) { logLine("alert: %s", message.c_str()); };
    // What's in a field stays out of the log, since it can be a password.
    client.textFieldFocused = [](const Biscotti::TextField& field) {
        logLine("text field focused, %zu bytes in it%s", field.value.size(), field.password ? ", a password" : "");
        fieldFocused = true;
        fieldEnterOnOk = field.enterOnOk;
        if (display)
            display->showKeyboard(field.value, field.placeholder, field.maxLength, field.password, false);
    };
    client.textFieldTapped = [](const Biscotti::TextField& field) {
        fieldEnterOnOk = field.enterOnOk;
        if (display)
            display->reopenKeyboard(field.value, field.placeholder, field.maxLength, field.password, false, "tap");
    };
    client.textFieldBlurred = [] {
        fieldFocused = false;
        if (display)
            display->hideKeyboard();
    };

    bool standInWanted = false;
    bool dumpUnits = false;
    if (FILE* file = fopen((std::string(kDir) + "/player.txt").c_str(), "r")) {
        char line[64];
        while (fgets(line, sizeof(line), file)) {
            standInWanted = standInWanted || !strncmp(line, "standin", 7) || !strncmp(line, "fail", 4) || !strncmp(line, "ad ", 3);
            dumpUnits = dumpUnits || !strncmp(line, "dump", 4);
        }
        fclose(file);
    }
    std::unique_ptr<StandInPlayer> standIn;
    std::unique_ptr<Media::PagePlayer> ownPlayer;
    Biscotti::Player* player;
    if (standInWanted) {
        standIn = std::make_unique<StandInPlayer>(std::string(kDir) + "/player.txt", [](const std::string& line) { logLine("%s", line.c_str()); });
        player = standIn.get();
    } else {
        Media::PagePlayer::Options options;
        options.caFile = Biscotti::trustRootsFile();
        // The agent the page's own requests go out with, so the site sees one browser.
        options.userAgent = Biscotti::defaultUserAgent();
        options.log = [](const std::string& line) { logLine("player: %s", line.c_str()); };
        if (dumpUnits)
            options.dumpPath = std::string(kDir) + "/units.bin";
        ownPlayer = std::make_unique<Media::PagePlayer>(std::move(options));
        player = &ownPlayer->player();
        playerVideo = &ownPlayer->videoSource();
    }
    {
        engineProgress("create page");
        logLine("creating the page...");
        double pageStart = nowMs();
        // Straight into the screen's page buffer, which the GPU reads, unless it's composited.
        bool painting = display && !compositing;
        Biscotti::View view(pageWidth, pageHeight, std::move(client), painting ? display->pagePixels() : nullptr,
            painting ? display->pageStride() : 0);
        if (compositing)
            view.setCompositing(true);
        // Touches and buttons both reach the page, for window.wiiu.capabilities.
        view.setInput({ true, true, true });
        gamePadPage.attach(view, getenv, "webtest");
        logLine("page created in %.1f ms", nowMs() - pageStart);
        auto url = startURL();
        auto origin = originOf(url);
        if (!origin.empty()) {
            view.setPlayer(player, { origin });
            logLine("window.wiiu.player for %s, %s", origin.c_str(), standIn ? "played by the stand-in" : "played by the console");
        }
        logLine("loading %s", url.c_str());
        // The page may never say it started loading, so the load's time counts from here.
        loadStart = nowMs();
        view.load(url);

        unsigned frames = 0;
        double frameTotal = 0;
        double frameWorst = 0;
        // What composited frames cost since the last 10 s report: how many, the time in each part
        // and what got painted summed, the longest paint, and the last frame's layers. Then the most
        // draws, draw time and context states one composite took, and how many went past the
        // screen's soft budget for a frame.
        unsigned composites = 0;
        Biscotti::View::CompositeCosts compositeTotal;
        Biscotti::View::CompositeCosts lastComposite;
        Biscotti::View::CompositeCosts slowestComposite;
        double worstPaint = 0;
        unsigned mostCompositeDraws = 0;
        double worstCompositeDraw = 0;
        unsigned mostCompositeContextStates = 0;
        unsigned compositesOverBudget = 0;
        double scrollFrom = 0;
        double nextScroll = 0;
        int scrollSteps = 0;
        // How often the collector stops threads to scan them, logged every 10 s while it changes.
        // The first time, three collections go to the collector thread, which stops this one.
        double stopsLogged = nowMs();
        unsigned stopsSeen = 0;
        bool handedCollections = false;
        std::vector<Present::Rect> changed;
        bool pressEnter = false;

        while (!quitting) {
            double frameStart = nowMs();
            uint32_t writerStepsAtStart = wiiu_writer_steps();
            uint32_t writerBusyAtStart = wiiu_writer_busy_ms();
            uint32_t frameTicks = profile.ticks();
            engineProgress("input");
            applyInput(view);
            if (scriptedScroll && frames && scrollSteps < 24) {
                if (!scrollFrom)
                    scrollFrom = nowMs() + 12000;
                if (nowMs() >= scrollFrom && nowMs() >= nextScroll) {
                    if (!scrollSteps)
                        logLine("scripted scroll: Down 12 times, then Up 12 times, 700 ms apart");
                    auto key = scrollSteps < 12 ? Biscotti::Key::Down : Biscotti::Key::Up;
                    view.key(key, true);
                    view.key(key, false);
                    nextScroll = nowMs() + 700;
                    if (++scrollSteps == 24)
                        logLine("scripted scroll done");
                }
            }
            if (pressEnter) {
                pressEnter = false;
                view.enterForOk();
            }
            if (display) {
                std::string typed;
                auto answer = display->keyboardAnswer(typed);
                if (answer == Present::Screen::KeyboardAnswer::Ok) {
                    bool typedIn = view.setTextFieldValue(typed);
                    logLine("keyboard: OK with %zu bytes%s", typed.size(), typedIn ? "" : ", but no text field has focus now");
                    // Enter goes a loop later, once the page has had the text.
                    pressEnter = typedIn && Biscotti::View::okSendsEnter(fieldEnterOnOk, typed);
                } else if (answer == Present::Screen::KeyboardAnswer::Cancel)
                    logLine("keyboard: canceled");
            }
            engineProgress("iterate");
            Biscotti::iterate();

            bool painted;
            Present::Rect box;
            uint32_t boxColor = standIn ? standInColor(standIn->status()) : 0;
            if (compositing) {
                // What the screen has shown goes to the View first, which frees a texture to draw into.
                composedPage.takeShown([&](const GX2Texture* texture, OSTime done) { view.textureShown(texture, done); });
                engineProgress("composite");
                painted = view.composite();
                if (painted) {
                    auto costs = view.lastCompositeCosts();
                    ++composites;
                    compositeTotal.update += costs.update;
                    compositeTotal.paint += costs.paint;
                    compositeTotal.draw += costs.draw;
                    compositeTotal.draws += costs.draws;
                    mostCompositeDraws = std::max(mostCompositeDraws, costs.draws);
                    worstCompositeDraw = std::max(worstCompositeDraw, costs.draw);
                    mostCompositeContextStates = std::max(mostCompositeContextStates, costs.contextStates);
                    if (costs.draws > Present::Screen::kDrawBudget || costs.draw > Present::Screen::kDrawBudgetMs)
                        ++compositesOverBudget;
                    compositeTotal.paintedTiles += costs.paintedTiles;
                    compositeTotal.paintedPixels += costs.paintedPixels;
                    compositeTotal.gpuWaits += costs.gpuWaits;
                    compositeTotal.paintAlloc += costs.paintAlloc;
                    compositeTotal.paintWalk += costs.paintWalk;
                    compositeTotal.paintRecord += costs.paintRecord;
                    compositeTotal.paintReplay += costs.paintReplay;
                    compositeTotal.paintGlyphs += costs.paintGlyphs;
                    compositeTotal.paintOperations += costs.paintOperations;
                    compositeTotal.uploadWait += costs.uploadWait;
                    compositeTotal.uploadCopy += costs.uploadCopy;
                    compositeTotal.uploadFlush += costs.uploadFlush;
                    compositeTotal.tilesInPlace += costs.tilesInPlace;
                    compositeTotal.tilesThroughBuffer += costs.tilesThroughBuffer;
                    compositeTotal.tilesInView += costs.tilesInView;
                    compositeTotal.tilesNearView += costs.tilesNearView;
                    compositeTotal.tilesWaiting += costs.tilesWaiting;
                    if (costs.paint > worstPaint) {
                        worstPaint = costs.paint;
                        slowestComposite = costs;
                    }
                    lastComposite = costs;
                    bool boxShown = view.videoRect(box.x, box.y, box.width, box.height);
                    engineProgress("hand over");
                    composedPage.publish(view.compositedTexture(), boxShown ? &box : nullptr, boxColor);
                }
            } else {
                // The main thread's frames skip copying the page while it's locked, and show the
                // last one.
                engineProgress("lock page");
                if (display)
                    display->lockPage();
                engineProgress("paint");
                changed.clear();
                painted = view.paint([&](const uint32_t*, int, int x, int y, int width, int height) {
                    changed.push_back({ x, y, width, height });
                });
                bool boxShown = view.videoRect(box.x, box.y, box.width, box.height);
                engineProgress("hand over");
                if (display)
                    display->unlockPage(changed, boxShown ? &box : nullptr, boxColor);
            }
            if (painted) {
                double ms = nowMs() - frameStart;
                frameTotal += ms;
                frameWorst = ms > frameWorst ? ms : frameWorst;
                ++frames;
                // Whether the SD card writer had the card during a slow frame, which tells a stall
                // behind it from one in the engine.
                if (ms > 500) {
                    uint32_t writerSteps = wiiu_writer_steps();
                    bool writing = (writerStepsAtStart & 1) || writerSteps != writerStepsAtStart;
                    const char* busy = wiiu_writer_busy();
                    if (writing)
                        logLine("slow frame %u: %.0f ms, SD card write in flight for %u ms of it (%s)", frames, ms,
                            wiiu_writer_busy_ms() - writerBusyAtStart, busy ? busy : "done by the end");
                    else
                        logLine("slow frame %u: %.0f ms, no SD card write in flight", frames, ms);
                }
                if (frames <= 5 && compositing) {
                    auto costs = view.lastCompositeCosts();
                    logLine("frame %u: %.1f ms, update %.1f, paint %.1f (%u tiles, %.2f Mpx, %u GPU waits), draw %.1f, "
                        "%u layers, %u painting, biggest %dx%d, %s", frames, ms, costs.update, costs.paint, costs.paintedTiles,
                        costs.paintedPixels / 1e6, costs.gpuWaits, costs.draw, costs.layers, costs.paintingLayers,
                        costs.biggestLayerWidth, costs.biggestLayerHeight, tilePathsText(costs).c_str());
                } else if (frames <= 5)
                    logLine("frame %u: %.1f ms", frames, ms);
            }
            profile.frame(frames, frameTicks);

            if (nowMs() - stopsLogged >= 10000) {
                if (!handedCollections) {
                    handedCollections = true;
                    engineProgress("collect");
                    double start = nowMs();
                    for (int round = 0; round < 3; ++round)
                        Biscotti::collectOnCollectorThread();
                    logLine("three collections handed to the collector thread in %.1f ms", nowMs() - start);
                }
                stopsLogged = nowMs();
                if (compositing) {
                    auto memory = Biscotti::compositingMemory();
                    if (composites)
                        logLine("composite: %u frames, update %.1f ms, paint %.1f ms, draw %.1f ms on average, paint at worst %.1f ms, "
                            "painted %u tiles and %.2f Mpx in all, %u GPU waits, %u layers, %u painting, biggest %dx%d, "
                            "GPU memory %.1f MiB, at most %.1f MiB", composites, compositeTotal.update / composites,
                            compositeTotal.paint / composites, compositeTotal.draw / composites, worstPaint,
                            compositeTotal.paintedTiles, compositeTotal.paintedPixels / 1e6, compositeTotal.gpuWaits,
                            lastComposite.layers, lastComposite.paintingLayers, lastComposite.biggestLayerWidth,
                            lastComposite.biggestLayerHeight, memory.now / 1048576.0, memory.peak / 1048576.0);
                    else
                        logLine("composite: no frames, GPU memory %.1f MiB, at most %.1f MiB", memory.now / 1048576.0,
                            memory.peak / 1048576.0);
                    if (composites)
                        logLine("composite, slowest paint: %.1f ms, %u tiles, %.2f Mpx, %u GPU waits, %u layers painted (%u whole, "
                            "%u new or resized), biggest paint %dx%d in a %dx%d layer, %s", slowestComposite.paint,
                            slowestComposite.paintedTiles, slowestComposite.paintedPixels / 1e6, slowestComposite.gpuWaits,
                            slowestComposite.layersPainted, slowestComposite.wholeLayersPainted,
                            slowestComposite.newOrResizedLayersPainted, slowestComposite.biggestPaintWidth,
                            slowestComposite.biggestPaintHeight, slowestComposite.biggestPaintLayerWidth,
                            slowestComposite.biggestPaintLayerHeight,
                            slowestComposite.biggestPaintLayerName.empty() ? "unnamed" : slowestComposite.biggestPaintLayerName.c_str());
                    if (composites)
                        logLine("composite, tiles: slowest paint %s; all frames %s", tilePathsText(slowestComposite).c_str(),
                            tilePathsText(compositeTotal).c_str());
                    if (composites && paintSplit != PaintSplit::Off) {
                        logLine("composite, slowest paint split: %s", paintSplitText(slowestComposite).c_str());
                        logLine("paint split: %u frames, paint %.1f ms, %u tiles, %.2f Mpx: %s", composites, compositeTotal.paint,
                            compositeTotal.paintedTiles, compositeTotal.paintedPixels / 1e6, paintSplitText(compositeTotal).c_str());
                    }
                    if (composites) {
                        logLine("composite, draws: %.1f a frame on average and %u at most, draw %.2f ms at worst, %u context states "
                            "in a frame at most", static_cast<double>(compositeTotal.draws) / composites, mostCompositeDraws,
                            worstCompositeDraw, mostCompositeContextStates);
                    }
                    if (compositesOverBudget)
                        logLine("composite, draws: warning: %u of %u frames went past %u draws or %.0f ms drawing", compositesOverBudget,
                            composites, Present::Screen::kDrawBudget, Present::Screen::kDrawBudgetMs);
                    if (compositing) {
                        auto threads = Biscotti::takePaintThreadsLine();
                        if (!threads.empty())
                            logLine("%s", threads.c_str());
                    }
                    composites = 0;
                    compositeTotal = { };
                    slowestComposite = { };
                    worstPaint = 0;
                    mostCompositeDraws = 0;
                    worstCompositeDraw = 0;
                    mostCompositeContextStates = 0;
                    compositesOverBudget = 0;
                }
                if (display) {
                    auto counts = display->takeCountLines();
                    if (!counts.counts.empty())
                        logLine("screen: %s", counts.counts.c_str());
                    if (!counts.warning.empty())
                        logLine("screen: %s", counts.warning.c_str());
                }
                auto stops = Biscotti::threadStops();
                if (stops.count != stopsSeen) {
                    stopsSeen = stops.count;
                    logLine("collector stopped threads %u times, longest %.0f us", stops.count, stops.longestMicroseconds);
                }
            }

            // About 30 frames a second, 60 while a finger or a glide moves the page, and the rest of
            // each frame goes to the main thread.
            engineProgress("sleep");
            double spent = nowMs() - frameStart;
            int floor = gestures->loopFloorMs();
            OSSleepTicks(OSMillisecondsToTicks(spent < floor - 1 ? floor - static_cast<int>(spent) : 1));
        }

        finishProfile();
        if (frames)
            logLine("frames %u, average %.1f ms, worst %.1f ms", frames, frameTotal / frames, frameWorst);
        auto stops = Biscotti::threadStops();
        logLine("collector stopped threads %u times, longest %.0f us", stops.count, stops.longestMicroseconds);
    }
    // The main thread has let go of its pictures by now, and the player's audio has to stop
    // before the engine stops AX.
    playerVideo = nullptr;
    ownPlayer.reset();
    if (compositing)
        Biscotti::stopCompositing();
    Biscotti::shutdown();
    return 0;
}

} // namespace

// Every RELEASE_ASSERT and CRASH() in WebKit ends in abort(), and so does libstdc++'s terminate, but
// wut's abort only puts "Abort called" on the screen. The link wraps abort (-Wl,--wrap=abort) so the
// call stack gets into results.txt first. The addresses are where the loader put the RPX, and the
// __wrap_abort one lines them up with the ELF.
extern "C" [[noreturn]] void __real_abort();
extern "C" [[noreturn]] void __wrap_abort()
{
    // No locks and no allocation: the abort can come from a failed allocation.
    char line[80];
    OSReport("webtest: abort called from %p, __wrap_abort at %p\n", __builtin_return_address(0), reinterpret_cast<void*>(&__wrap_abort));
    int length = snprintf(line, sizeof(line), "abort called from %p, __wrap_abort at %p\n", __builtin_return_address(0),
        reinterpret_cast<void*>(&__wrap_abort));
    wiiu_log_write_now(resultsLog, line, length);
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
        OSReport("webtest:   from %08x\n", static_cast<unsigned>(frame[1]));
        length = snprintf(line, sizeof(line), "  from %08x\n", static_cast<unsigned>(frame[1]));
        wiiu_log_write_now(resultsLog, line, length);
    }
    __real_abort();
}

// For an engine built with -fstack-protector-strong -mstack-protector-guard=global: the guard every
// protected frame copies, and what runs when a frame's copy changed before it returned. The guard
// has a zero byte, since most overruns come from string copies.
extern "C" {
uintptr_t __stack_chk_guard = 0x0aff0d00;
}
extern "C" [[noreturn]] void __stack_chk_fail()
{
    OSReport("webtest: stack guard overwritten in the function that returns to %p\n", __builtin_return_address(0));
    char line[80];
    int length = snprintf(line, sizeof(line), "stack guard overwritten in the function that returns to %p\n",
        __builtin_return_address(0));
    wiiu_log_write_now(resultsLog, line, length);
    abort();
}

int main(int, char**)
{
    // Kept up to ProcUI's shutdown, which happens inside run().
    static OSThread thread;
    bool started = false;
    std::unique_ptr<Present::Screen> screen;
    std::unique_ptr<Present::GamePadInput> input;
    bool videoSourceSet = false;
    bool pageSourceSet = false;

    Biscotti::AppHooks hooks;
    hooks.start = [&] {
        resultsLog = wiiu_log_open((std::string(kDir) + "/results.txt").c_str());
        // libstdc++'s terminate says what was thrown on stderr, and WebKit logs there too.
        if (freopen((std::string(kDir) + "/stderr.txt").c_str(), "w", stderr))
            setvbuf(stderr, nullptr, _IONBF, 0);
        logLine("webtest, malloc in use %u KiB", static_cast<unsigned>(wiiu_malloc_in_use()) / 1024);
        if (FILE* file = fopen((std::string(kDir) + "/compositing.txt").c_str(), "r")) {
            char word[16] = { };
            char second[16] = { };
            int words = fscanf(file, "%15s %15s", word, second);
            compositingWanted = words >= 1 && !strcmp(word, "composite");
            scriptedScroll = compositingWanted && words == 2 && !strcmp(second, "scroll");
            fclose(file);
        }
        // A GamePad that mirrors the TV with "mirror" in gamepad.txt, the log otherwise.
        if (FILE* file = fopen((std::string(kDir) + "/gamepad.txt").c_str(), "r")) {
            char word[16] = { };
            if (fscanf(file, "%15s", word) == 1 && !strcmp(word, "mirror"))
                gamePadMirrors = true;
            fclose(file);
        }
        Present::Layout tvLayout { Present::kWholeScreen, false };
        Present::Layout gamePadLayout { gamePadMirrors ? Present::kWholeScreen : Present::Rect { }, !gamePadMirrors };
        screen = std::make_unique<Present::Screen>(tvLayout, gamePadLayout);
        if (screen->start()) {
            display = screen.get();
            pageWidth = screen->pageWidth();
            pageHeight = screen->pageHeight();
            logLine("TV %dx%d through GX2, GamePad %s", pageWidth, pageHeight, gamePadMirrors ? "mirrors it" : "shows the log");
        } else
            logLine("no screen: %s", screen->error());
        logImageReady = !gamePadMirrors && logImage.init();
        // The keyboard gets each sample first while it's up.
        input = std::make_unique<Present::GamePadInput>(display);
        input->setRepeat(gamePadPage.repeatButtons(), OSMillisecondsToTicks(400), OSMillisecondsToTicks(80));
        gamePad = input.get();

        checkConditionFields();
        OSSetThreadName(OSGetCurrentThread(), "main");
        startWatchdog();
        startLogThread();

        void* stack = memalign(16, kStackSize);
        int core = 1, priority = 17;
        wiiu_thread_place("ENGINE", &core, &priority);
        started = stack && OSCreateThread(&thread, runEngine, 0, nullptr, static_cast<uint8_t*>(stack) + kStackSize, kStackSize, priority,
            static_cast<OSThreadAttributes>(wiiu_thread_affinity(core)));
        if (started) {
            OSSetThreadName(&thread, "engine");
            OSResumeThread(&thread);
        } else
            logLine("couldn't start the engine thread");
        mainProgress("ProcUI");
        return true;
    };
    // A frame a vsync, which the screen waits for, and nothing else, since the engine thread shares
    // this core.
    hooks.frame = [&] {
        if (outOfMemory)
            appLoop->requestExit();
        mainProgress("GamePad");
        gamePad->poll();
        mainProgress("frame");
        if (display && !videoSourceSet) {
            if (auto* source = playerVideo.load()) {
                display->setVideoSource(source);
                videoSourceSet = true;
            }
        }
        if (display && compositing && !pageSourceSet) {
            display->setPageSource(&composedPage);
            pageSourceSet = true;
        }
        if (display)
            display->frame();
        else
            OSSleepTicks(OSMillisecondsToTicks(16));
        mainProgress("ProcUI");
    };
    hooks.exit = [&] {
        // The screen lets go of the player's pictures and the page's texture before the engine thread
        // ends the player and the View.
        if (display) {
            display->setVideoSource(nullptr);
            display->setPageSource(nullptr);
        }
        quitting = true;
        bool engineStopped = !started || Present::joinWithin(thread, 5000, "engine");
        bool watchdogStopped = !watchdogStarted || Present::joinWithin(watchdogThread, 500, "watchdog");
        bool logStopped = !logThreadStarted || Present::joinWithin(logThread, 500, "GamePad log");
        if (!engineStopped || !watchdogStopped || !logStopped) {
            // A surviving worker keeps the screen, input, logs and App for the process.
            input.release();
            screen.release();
            OSReport("exit: a worker is still running, keeping its dependencies\n");
            return;
        }
        bool locked = Present::lockWithin(logLock, 500, Present::consoleMs, Present::consoleSleepOneMs);
        if (locked) {
            wiiu_log_close(std::exchange(resultsLog, -1));
            logLock.unlock();
        }
        wiiu_writer_flush_for(3000);
        gamePad = nullptr;
        input.reset();
        display = nullptr;
        screen.reset();
    };

    // The app's lines go to results.txt and the system log, like the rest of webtest's.
    Biscotti::AppPlatform platform = Biscotti::App::consolePlatform();
    platform.log = [](const std::string& line) {
        if (quitting)
            OSReport("webtest: %s\n", line.c_str());
        else
            logLine("%s", line.c_str());
    };
    // The engine can still call App after a bounded join returns.
    appLoop = new Biscotti::App("webtest", hooks, { }, platform);
    appLoop->profile().setDirectory(kDir);
    return appLoop->run();
}
