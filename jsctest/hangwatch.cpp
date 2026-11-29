#include "hangwatch.h"

#include "codeanchor.h"

#include <coreinit/alarm.h>
#include <coreinit/debug.h>
#include <coreinit/spinlock.h>
#include <coreinit/time.h>

// wut's malloc lock and WTF's stoppedThreadCount are static, so they're found from the code of a
// function that uses them.
extern "C" void mallocLockFunction() __asm__("__syscall_malloc_lock");
extern "C" void threadResumeFunction() __asm__("_ZN3WTF6Thread6resumeERKNS_19ThreadSuspendLockerE");

namespace jsctest::hangwatch {

namespace {

constexpr unsigned kAnchorInstructions = 32;
constexpr uint32_t kStackSize = 16 * 1024;

char tail[kTailLines][kTailSize];
volatile unsigned tailCount;

volatile uint32_t mainPasses;
volatile uint32_t alarmTicks;
volatile bool stopping;

OSAlarm alarm;
OSThread watchdog;
alignas(16) uint8_t watchdogStack[kStackSize];
bool running;

OSThread* watchedJSC;
OSThread* watchedMain;
const OSSpinLock* mallocLock;
const volatile uint32_t* stoppedThreadCount;
OSTime ticksPerMs;

void alarmTick(OSAlarm*, OSContext*)
{
    alarmTicks = alarmTicks + 1;
}

uint32_t anchor(void (*function)())
{
    return decodeAnchor(reinterpret_cast<const uint32_t*>(function), kAnchorInstructions);
}

const char* whose(uint32_t owner)
{
    if (!owner)
        return "nobody";
    if (owner == reinterpret_cast<uintptr_t>(watchedJSC))
        return "the jsc thread";
    if (owner == reinterpret_cast<uintptr_t>(watchedMain))
        return "the main thread";
    return "another thread";
}

// The registers are the ones Cafe OS saved when it last switched away from the thread, so they're
// stale for a thread that is running.
void reportThread(const char* name, const OSThread* thread)
{
    if (!thread) {
        OSReport("jsctest watchdog: no %s\n", name);
        return;
    }
    OSReport("jsctest watchdog: %s %08x state %x priority %d srr0 %08x lr %08x r1 %08x queue %08x mutex %08x\n",
        name, static_cast<unsigned>(reinterpret_cast<uintptr_t>(thread)), static_cast<unsigned>(thread->state),
        static_cast<int>(thread->priority), static_cast<unsigned>(thread->context.srr0), static_cast<unsigned>(thread->context.lr),
        static_cast<unsigned>(thread->context.gpr[1]), static_cast<unsigned>(reinterpret_cast<uintptr_t>(thread->queue)),
        static_cast<unsigned>(reinterpret_cast<uintptr_t>(thread->mutex)));
}

__attribute__((noinline)) void reportStall(OSTime mainStill, OSTime alarmStill)
{
    OSReport("jsctest watchdog: main loop still for %u ms at pass %u, core 1 alarm still for %u ms at tick %u\n",
        static_cast<unsigned>(mainStill / ticksPerMs), static_cast<unsigned>(mainPasses),
        static_cast<unsigned>(alarmStill / ticksPerMs), static_cast<unsigned>(alarmTicks));
    reportThread("jsc thread", watchedJSC);
    reportThread("main thread", watchedMain);
    if (mallocLock) {
        uint32_t owner = mallocLock->owner;
        OSReport("jsctest watchdog: malloc lock %08x owner %08x (%s) recursion %u\n",
            static_cast<unsigned>(reinterpret_cast<uintptr_t>(mallocLock)), static_cast<unsigned>(owner), whose(owner),
            static_cast<unsigned>(mallocLock->recursion));
    } else
        OSReport("jsctest watchdog: malloc lock not found\n");
    if (stoppedThreadCount)
        OSReport("jsctest watchdog: WTF stoppedThreadCount %u\n", static_cast<unsigned>(*stoppedThreadCount));
    else
        OSReport("jsctest watchdog: WTF stoppedThreadCount not found\n");
    unsigned count = tailCount;
    unsigned first = count > kTailLines ? count - kTailLines : 0;
    for (unsigned i = first; i < count; ++i)
        OSReport("jsctest watchdog: line %u: %.*s\n", i + 1, static_cast<int>(kTailSize), tail[i % kTailLines]);
}

int watch(int, const char**)
{
    OSTime period = 500 * ticksPerMs;
    OSTime stale = 3000 * ticksPerMs;
    OSTime repeat = 5000 * ticksPerMs;
    uint32_t lastMain = mainPasses;
    uint32_t lastAlarm = alarmTicks;
    OSTime mainSince = OSGetSystemTime();
    OSTime alarmSince = mainSince;
    OSTime reportedAt = 0;
    bool reported = false;
    while (!stopping) {
        OSSleepTicks(period);
        OSTime now = OSGetSystemTime();
        if (mainPasses != lastMain) {
            lastMain = mainPasses;
            mainSince = now;
        }
        if (alarmTicks != lastAlarm) {
            lastAlarm = alarmTicks;
            alarmSince = now;
        }
        if (now - mainSince < stale && now - alarmSince < stale) {
            if (reported)
                OSReport("jsctest watchdog: core 1 moving again, pass %u, tick %u\n", static_cast<unsigned>(lastMain), static_cast<unsigned>(lastAlarm));
            reported = false;
            continue;
        }
        if (reported && now - reportedAt < repeat)
            continue;
        reportStall(now - mainSince, now - alarmSince);
        reported = true;
        reportedAt = now;
    }
    return 0;
}

} // namespace

void noteLine(const char* line)
{
    char* slot = tail[tailCount % kTailLines];
    unsigned i = 0;
    for (; i + 1 < kTailSize && line[i]; ++i)
        slot[i] = line[i];
    slot[i] = 0;
    tailCount = tailCount + 1;
}

unsigned copyTail(char lines[kTailLines][kTailSize])
{
    unsigned count = tailCount;
    unsigned first = count > kTailLines ? count - kTailLines : 0;
    for (unsigned i = first; i < count; ++i)
        __builtin_memcpy(lines[i - first], tail[i % kTailLines], kTailSize);
    return count - first;
}

bool start(OSThread* jscThread, OSThread* mainThread)
{
    watchedJSC = jscThread;
    watchedMain = mainThread;
    mallocLock = reinterpret_cast<const OSSpinLock*>(mallocLockAddress());
    stoppedThreadCount = reinterpret_cast<const volatile uint32_t*>(stoppedThreadCountAddress());
    ticksPerMs = OSMillisecondsToTicks(1);
    OSCreateAlarm(&alarm);
    OSSetPeriodicAlarm(&alarm, OSGetTime() + 100 * ticksPerMs, 100 * ticksPerMs, alarmTick);
    running = OSCreateThread(&watchdog, watch, 0, nullptr, watchdogStack + kStackSize, kStackSize, 1, OS_THREAD_ATTRIB_AFFINITY_CPU2);
    if (!running) {
        OSCancelAlarm(&alarm);
        return false;
    }
    OSSetThreadName(&watchdog, "jsctest watchdog");
    OSResumeThread(&watchdog);
    return true;
}

void mainLoopPass()
{
    mainPasses = mainPasses + 1;
}

void stop()
{
    if (!running)
        return;
    stopping = true;
    OSCancelAlarm(&alarm);
    OSJoinThread(&watchdog, nullptr);
    running = false;
}

uint32_t mallocLockAddress()
{
    return anchor(mallocLockFunction);
}

uint32_t stoppedThreadCountAddress()
{
    return anchor(threadResumeFunction);
}

} // namespace jsctest::hangwatch
