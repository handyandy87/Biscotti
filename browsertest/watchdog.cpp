#include "watchdog.h"

#include "stackwalk.h"

#include <coreinit/debug.h>
#include <coreinit/memorymap.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

extern "C" void __syscall_malloc_lock(void*);

namespace browsertest {

namespace {

volatile uint32_t mainBeats;
volatile uint32_t engineBeats;
const char* volatile engineStep = "starting";
volatile bool mainWatched = true;
volatile bool engineWatched;
std::atomic<bool> stopping { false };

char directory[128];
FILE* watchdogFile;
char watchdogBuffer[4096];

constexpr int kMaxLines = 48;
char reportLines[kMaxLines][112];
int reportCount;

void reportLine(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void reportLine(const char* fmt, ...)
{
    if (reportCount >= kMaxLines)
        return;
    va_list args;
    va_start(args, fmt);
    vsnprintf(reportLines[reportCount], sizeof(reportLines[0]), fmt, args);
    va_end(args);
    OSReport("browsertest watchdog: %s\n", reportLines[reportCount]);
    ++reportCount;
}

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

uint32_t readWord(uint32_t address)
{
    return *reinterpret_cast<const volatile uint32_t*>(static_cast<uintptr_t>(address));
}

// Whether low to high is a stack the walks can read: the right shape and mapped.
bool walkableStack(uint32_t low, uint32_t high)
{
    return stackShapeOk(low, high) && OSIsAddressValid(low) && OSIsAddressValid(high - 4);
}

// Whether thread is a thread Cafe OS made, and not a stale link: aligned, mapped and tagged.
bool realThread(const OSThread* thread)
{
    auto address = reinterpret_cast<uintptr_t>(thread);
    return address && !(address & 3) && OSIsAddressValid(address) && OSIsAddressValid(address + sizeof(OSThread) - 1)
        && thread->tag == OS_THREAD_TAG;
}

// A frame starts with the caller's stack pointer, and a function keeps its return address one word
// into its caller's frame.
void reportChain(const char* label, uint32_t frame, uint32_t low, uint32_t high)
{
    uint32_t returns[10];
    int count = walkChain(frame, low, high, readWord, returns, 10);
    char chain[112];
    size_t used = snprintf(chain, sizeof(chain), "  %s", label);
    for (int i = 0; i < count && used < sizeof(chain); ++i)
        used += snprintf(chain + used, sizeof(chain) - used, " %08x", static_cast<unsigned>(returns[i]));
    reportLine("%s", chain);
}

void reportThreads()
{
    OSThread* thread = OSGetCurrentThread();
    for (int guard = 0; realThread(thread->activeLink.prev) && guard < 64; ++guard)
        thread = thread->activeLink.prev;
    for (int count = 0; realThread(thread) && count < 64; ++count, thread = thread->activeLink.next) {
        const char* name = thread->name && OSIsAddressValid(reinterpret_cast<uintptr_t>(thread->name)) ? thread->name : "(no name)";
        // Cafe OS's own threads only wait for work.
        if (name[0] == '{' || !strcmp(name, "Alarm Thread") || !strcmp(name, "Callback Thread"))
            continue;
        auto& context = thread->context;
        reportLine("%s %08x: state %d, priority %d, pc %08x, lr %08x, queue %08x, mutex %08x", name,
            static_cast<unsigned>(reinterpret_cast<uintptr_t>(thread)), thread->state,
            static_cast<int>(thread->priority), static_cast<unsigned>(context.srr0), static_cast<unsigned>(context.lr),
            static_cast<unsigned>(reinterpret_cast<uintptr_t>(thread->queue)), static_cast<unsigned>(reinterpret_cast<uintptr_t>(thread->mutex)));
        auto low = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(thread->stackEnd));
        auto high = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(thread->stackStart));
        if (!walkableStack(low, high)) {
            reportLine("  stack %08x to %08x, not walked", static_cast<unsigned>(low), static_cast<unsigned>(high));
            continue;
        }
        reportChain("saved", context.gpr[1], low, high);
        if (thread->state == OS_THREAD_STATE_RUNNING && thread != OSGetCurrentThread()) {
            if (uint32_t live = findLiveFrame(context.gpr[1], low, high, readWord))
                reportChain("live?", live, low, high);
        }
    }
}

int runWatchdog(int, const char**)
{
    // newlib sets up a thread's state the first time it formats anything, and that allocates. A
    // stuck thread may be holding the heap by the time the watchdog reports, so it happens now.
    char warm[16];
    snprintf(warm, sizeof(warm), "%d", 1);

    uint32_t lastMain = mainBeats;
    uint32_t lastEngine = engineBeats;
    unsigned mainStill = 0;
    unsigned engineStill = 0;
    for (unsigned seconds = 1; !stopping; ++seconds) {
        // A second in tenths, so the app's exit doesn't wait on it.
        for (int tenth = 0; tenth < 10 && !stopping; ++tenth)
            OSSleepTicks(OSMillisecondsToTicks(100));
        if (stopping)
            break;
        uint32_t mainNow = mainBeats;
        uint32_t engineNow = engineBeats;
        mainStill = mainNow != lastMain || !mainWatched ? 0 : mainStill + 1;
        engineStill = engineNow != lastEngine || !engineWatched ? 0 : engineStill + 1;
        lastMain = mainNow;
        lastEngine = engineNow;
        // Once when something has been still for three seconds, then every fifteen.
        unsigned still = std::max(mainStill, engineStill);
        if (still != 3 && !(still > 3 && !(still % 15)))
            continue;
        reportCount = 0;
        reportLine("at %u s: main loop still for %u s, engine at %s still for %u s, runWatchdog at %08x", seconds,
            mainStill, engineStep, engineStill, static_cast<unsigned>(reinterpret_cast<uintptr_t>(&runWatchdog)));
        reportLine("malloc lock held by %08x, wut sync lock by %08x", static_cast<unsigned>(wutSpinLockOwner(0)),
            static_cast<unsigned>(wutSpinLockOwner(1)));
        reportThreads();

        struct stat info;
        reportLine("SD card: %s", !stat(directory, &info) ? "answers" : "stat failed");
        if (watchdogFile) {
            for (int row = 0; row < reportCount; ++row) {
                fputs(reportLines[row], watchdogFile);
                fputc('\n', watchdogFile);
            }
            fflush(watchdogFile);
            fsync(fileno(watchdogFile));
            reportLine("saved to watchdog.txt");
        }
    }
    return 0;
}

OSThread watchdogThread;
bool watchdogStarted;

} // namespace

void mainBeat()
{
    mainBeats = mainBeats + 1;
}

void engineBeat(const char* step)
{
    if (step)
        engineStep = step;
    engineBeats = engineBeats + 1;
}

void watchMain(bool watched)
{
    mainWatched = watched;
    mainBeats = mainBeats + 1;
}

void watchEngine(bool watched)
{
    engineWatched = watched;
    engineBeats = engineBeats + 1;
}

void startWatchdog(const char* path)
{
    snprintf(directory, sizeof(directory), "%s", path);
    watchdogFile = fopen((std::string(path) + "/watchdog.txt").c_str(), "w");
    if (watchdogFile) {
        setvbuf(watchdogFile, watchdogBuffer, _IOFBF, sizeof(watchdogBuffer));
        // The first write sets up the file's lock and buffer while nothing is stuck yet.
        fputs("watchdog up\n", watchdogFile);
        fflush(watchdogFile);
    }
    alignas(16) static uint8_t stack[64 * 1024];
    if (OSCreateThread(&watchdogThread, runWatchdog, 0, nullptr, stack + sizeof(stack), sizeof(stack), 1, OS_THREAD_ATTRIB_AFFINITY_CPU0)) {
        OSSetThreadName(&watchdogThread, "watchdog");
        OSResumeThread(&watchdogThread);
        watchdogStarted = true;
    }
}

void stopWatchdog()
{
    stopping = true;
    if (watchdogStarted)
        OSJoinThread(&watchdogThread, nullptr);
    if (watchdogFile)
        fclose(watchdogFile);
    watchdogFile = nullptr;
}

} // namespace browsertest
