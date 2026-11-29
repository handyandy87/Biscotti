// The memory watchdog's thread and the engine thread's side of it. The thread is a bare OSThread with
// a static stack on the MEMORY row of the thread table (core 2), so it never runs JavaScript or takes
// WTF's per-thread state. Its check reads counters only: malloc's in-use word, MEM2's size and what
// the engine thread and the collector published. It never allocates and takes no lock but OSReport's.
// It hands a release to the engine thread through two sequence words, each with one writer, so no
// store needs a reservation. The guard's thread is a WTF thread, since stopping a script takes
// JavaScriptCore's trap lock, and hands its stops over the same way.

#include "config.h"

#include <atomic>
#include <coreinit/debug.h>
#include <coreinit/memexpheap.h>
#include <coreinit/memory.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <stdlib.h>
#include <wiiucompat.h>
#include <wtf/Threading.h>
#include "MemoryWatchdog.h"
#include "ThreadTimes.h"

namespace Biscotti {

static constexpr uint32_t kCheckMs = 1000;

static MemoryWatchdogConfig s_config;
static MemoryRelease s_release;
static void (*s_exhaustedHandler)();
static uint32_t s_heapSize;

// Watchdog thread to engine thread: the level, then the request number.
static std::atomic<uint32_t> s_requestLevel;
static std::atomic<uint32_t> s_requestSeq;
// Engine thread only.
static uint32_t s_handledSeq;
// Engine thread to watchdog thread.
static std::atomic<uint32_t> s_softCount;
static std::atomic<uint32_t> s_hardCount;
static std::atomic<uint32_t> s_lastFreed;
static std::atomic<uint32_t> s_exhausted;
// Collector to watchdog thread.
static std::atomic<uint32_t> s_jsHeap;
static std::atomic<uint32_t> s_collections;
// What the collector's observer keeps for the `gc:` line.
static CollectionLogConfig s_gcLog;
// The start is a 32-bit tick count: a 64-bit atomic isn't lock-free on this CPU, and no collection runs for the 69 s it takes to wrap.
static std::atomic<uint32_t> s_collectionStartTick;
static std::atomic<bool> s_collecting;
static std::atomic<uint32_t> s_collectionHeapBefore;
static std::atomic<uint32_t> s_collectionMillis;
// Watchdog thread to engine thread: why the by-kind line is wanted.
static std::atomic<uint32_t> s_breakdownWhy;

// The guard: its thread to the engine thread, the stop number, why and where; back, the last stop
// handled.
static MemoryGuardConfig s_guardConfig;
static void (*s_stopScript)();
static std::atomic<uint32_t> s_guardSeq;
static std::atomic<uint32_t> s_guardWhy;
static std::atomic<uint32_t> s_guardAt;
static std::atomic<uint32_t> s_guardHandled;
static RefPtr<Thread> s_guardThread;

static std::atomic<uint32_t> s_stop;
static bool s_started;
static OSThread s_thread __attribute__((aligned(16)));
static uint8_t s_stack[16 * 1024] __attribute__((aligned(16)));

// WEBKIT_THREAD_TIMES: the watchdog thread's reads of every thread's consumed core time.
static ThreadTimesConfig s_threadTimesConfig;
static ThreadTimes s_threadTimes;

static bool plausibleThread(const OSThread* thread)
{
    uintptr_t address = reinterpret_cast<uintptr_t>(thread);
    return address >= 0x02000000 && !(address & 7) && thread->tag == OS_THREAD_TAG;
}

// One pass over coreinit's active thread list, which links every thread. The list isn't locked, so a
// link is followed only to an address that holds a thread's tag, and a pass gives up after
// ThreadTimes::kMaxThreads steps either way.
static void sampleThreads()
{
    s_threadTimes.begin();
    OSThread* thread = OSGetCurrentThread();
    for (size_t steps = 0; steps < ThreadTimes::kMaxThreads && thread; ++steps) {
        OSThread* previous = thread->activeLink.prev;
        if (!previous || !plausibleThread(previous))
            break;
        thread = previous;
    }
    for (size_t steps = 0; steps < ThreadTimes::kMaxThreads && thread && plausibleThread(thread); ++steps) {
        uint32_t affinity = OSGetThreadAffinity(thread);
        int core = affinity == OS_THREAD_ATTRIB_AFFINITY_CPU0 ? 0 : affinity == OS_THREAD_ATTRIB_AFFINITY_CPU1 ? 1 : affinity == OS_THREAD_ATTRIB_AFFINITY_CPU2 ? 2 : -1;
        s_threadTimes.add({ static_cast<uint32_t>(reinterpret_cast<uintptr_t>(thread)), OSGetThreadName(thread), core, thread->coreTimeConsumedNs });
        thread = thread->activeLink.next;
    }
}

static void logThreadTimes()
{
    ThreadTimesReport report;
    sampleThreads();
    if (!s_threadTimes.finish(OSTicksToNanoseconds(OSGetSystemTime()), report))
        return;
    char line[512];
    formatThreadTimesLine(line, sizeof line, report);
    OSReport("%s\n", line);
}

static double nowSeconds()
{
    return OSTicksToMicroseconds(OSGetSystemTime()) / 1e6;
}

static uint32_t inUse()
{
    return static_cast<uint32_t>(wiiu_malloc_in_use());
}

// What malloc can still take: wut's sbrk block from MEM2 less what's allocated in it. Before the
// block is known, or when its size looks wrong, MEM2's whole size stands in for it.
static uint32_t heapSize()
{
    if (s_heapSize)
        return s_heapSize;
    uint32_t base = 0, mem2 = 0;
    OSGetMemBound(OS_MEM2, &base, &mem2);
    void* start = wiiu_malloc_heap_start();
    uint32_t block = start ? MEMGetSizeForMBlockExpHeap(start) : 0;
    if (block && block <= mem2) {
        s_heapSize = block;
        return block;
    }
    return mem2;
}

static void report(MemoryLevel level, uint32_t at, uint32_t freed, double ms)
{
    MiBText atText = mib(at), freedText = mib(freed);
    OSReport("memory: %s pressure at %u.%u MiB, freed %u.%u MiB, %u ms\n", level == MemoryLevel::Hard ? "hard" : "soft",
        atText.whole, atText.tenth, freedText.whole, freedText.tenth, static_cast<unsigned>(ms));
}

static int run(int, const char**)
{
    MemoryWatchdogPolicy policy(s_config);
    uint32_t peak = 0, slowestUs = 0;
    double threadTimesAt = nowSeconds();
    if (s_threadTimesConfig.seconds)
        logThreadTimes();
    while (!s_stop.load(std::memory_order_acquire)) {
        OSTime start = OSGetSystemTime();
        uint32_t used = inUse();
        if (used > peak)
            peak = used;
        double now = nowSeconds();
        MemoryLevel level = policy.check(used, now);
        if (!s_config.pressure && level != MemoryLevel::None)
            s_breakdownWhy.store(static_cast<uint32_t>(level == MemoryLevel::Hard ? BreakdownWhy::HardLine : BreakdownWhy::SoftLine), std::memory_order_release);
        if (s_config.pressure && level != MemoryLevel::None) {
            s_requestLevel.store(static_cast<uint32_t>(level), std::memory_order_relaxed);
            s_requestSeq.store(s_requestSeq.load(std::memory_order_relaxed) + 1, std::memory_order_release);
        }
        uint32_t us = static_cast<uint32_t>(OSTicksToMicroseconds(OSGetSystemTime() - start));
        if (us > slowestUs)
            slowestUs = us;
        if (policy.logDue(now)) {
            uint32_t size = heapSize();
            MemoryReading reading {
                used, size > used ? size - used : 0, s_jsHeap.load(std::memory_order_relaxed), s_collections.load(std::memory_order_relaxed), peak,
                s_softCount.load(std::memory_order_relaxed), s_hardCount.load(std::memory_order_relaxed), s_lastFreed.load(std::memory_order_relaxed), slowestUs
            };
            char line[256];
            formatMemoryLine(line, sizeof line, reading);
            OSReport("%s\n", line);
            if (s_config.survey) {
                struct wiiu_malloc_survey surveyed;
                ::wiiu_malloc_survey(&surveyed);
                HeapReading heap { static_cast<uint32_t>(surveyed.arena), static_cast<uint32_t>(surveyed.top), static_cast<uint32_t>(surveyed.freeChunks),
                    static_cast<uint32_t>(surveyed.freeBytes), static_cast<uint32_t>(surveyed.freeUnder32K), static_cast<uint32_t>(surveyed.largest),
                    static_cast<uint32_t>(surveyed.holes16K), static_cast<uint32_t>(surveyed.poolSlabs), static_cast<uint32_t>(surveyed.poolFree) };
                formatHeapLine(line, sizeof line, heap);
                OSReport("%s\n", line);
            }
            slowestUs = 0;
        }
        if (s_threadTimesConfig.seconds && now - threadTimesAt >= s_threadTimesConfig.seconds) {
            threadTimesAt = now;
            logThreadTimes();
        }
        for (uint32_t slept = 0; slept < kCheckMs && !s_stop.load(std::memory_order_acquire); slept += 100)
            OSSleepTicks(OSMillisecondsToTicks(100));
    }
    return 0;
}

static void guard()
{
    MemoryGuardPolicy policy(s_guardConfig.line(heapSize()), wiiu_malloc_reserve_releases());
    uint32_t handled = 0;
    while (!s_stop.load(std::memory_order_acquire)) {
        uint32_t seen = s_guardHandled.load(std::memory_order_acquire);
        if (seen != handled) {
            handled = seen;
            policy.handled();
        }
        uint32_t used = inUse();
        MemoryStop why = policy.check(used, wiiu_malloc_reserve_releases(), nowSeconds());
        if (why != MemoryStop::None) {
            MiBText at = mib(used);
            OSReport("memory: guard stopping the script at %u.%u MiB, %s\n", at.whole, at.tenth,
                why == MemoryStop::Reserve ? "a request took the reserve" : "over the line");
            s_guardWhy.store(static_cast<uint32_t>(why), std::memory_order_relaxed);
            s_guardAt.store(used, std::memory_order_relaxed);
            s_guardSeq.store(s_guardSeq.load(std::memory_order_relaxed) + 1, std::memory_order_release);
            if (s_stopScript)
                s_stopScript();
        }
        OSSleepTicks(OSMillisecondsToTicks(100));
    }
}

static void startGuard()
{
    s_guardConfig = MemoryGuardConfig::read(getenv);
    if (!s_guardConfig.on) {
        OSReport("memory: guard off (WEBKIT_MEMORY_GUARD=0), a page that runs malloc out aborts the app\n");
        return;
    }
    bool held = s_guardConfig.reserveMiB && wiiu_malloc_reserve(s_guardConfig.reserveMiB * kMiB);
    MiBText line = mib(s_guardConfig.line(heapSize())), heap = mib(heapSize());
    OSReport("memory: guard at %u.%u MiB in use (heap %u.%u MiB less %u), reserve %u MiB%s, WEBKIT_MEMORY_GUARD=0 turns it off\n", line.whole,
        line.tenth, heap.whole, heap.tenth, static_cast<unsigned>(s_guardConfig.headroomMiB), static_cast<unsigned>(s_guardConfig.reserveMiB),
        held || !s_guardConfig.reserveMiB ? "" : " not taken");
    s_guardThread = Thread::create("Memory guard"_s, guard);
}

void memoryWatchdogStart(MemoryRelease release)
{
    if (s_started || s_guardThread)
        return;
    s_config = MemoryWatchdogConfig::read(getenv, wiiu_diag_trace_enabled(nullptr));
    s_gcLog = CollectionLogConfig::read(getenv, wiiu_diag_trace_enabled(nullptr));
    s_threadTimesConfig = ThreadTimesConfig::read(getenv);
    s_release = release;
    startGuard();
    OSReport("memory: budget %u MiB, soft %u MiB, hard %u MiB, pressure releases %s, log every %u s\n", static_cast<unsigned>(s_config.budgetMiB),
        static_cast<unsigned>(s_config.softMiB), static_cast<unsigned>(s_config.hardMiB), s_config.pressure ? "on" : "off (WEBKIT_MEMORY_PRESSURE=1 turns them on)",
        static_cast<unsigned>(s_config.logSeconds));
    if (s_config.survey)
        OSReport("memory: heap survey on\n");
    if (s_threadTimesConfig.seconds)
        OSReport("threads: busy time every %u s (WEBKIT_THREAD_TIMES)\n", static_cast<unsigned>(s_threadTimesConfig.seconds));
    if (!s_config.pressure && !s_config.logSeconds && !s_threadTimesConfig.seconds) {
        OSReport("memory: watchdog off\n");
        return;
    }
    int core = 2, priority = 20;
    wiiu_thread_place("MEMORY", &core, &priority);
    auto attributes = static_cast<OSThreadAttributes>(wiiu_thread_affinity(core));
    if (!OSCreateThread(&s_thread, run, 0, nullptr, s_stack + sizeof s_stack, sizeof s_stack, priority, attributes)) {
        OSReport("memory: no watchdog thread\n");
        return;
    }
    OSSetThreadName(&s_thread, "Memory watchdog");
    OSResumeThread(&s_thread);
    s_started = true;
}

void memoryWatchdogStop()
{
    s_stop.store(1, std::memory_order_release);
    if (auto thread = std::exchange(s_guardThread, nullptr))
        thread->waitForCompletion();
    if (!s_started)
        return;
    OSJoinThread(&s_thread, nullptr);
    s_started = false;
}

// A stop the guard made: the hard release, the reserve again, then the app's handler. The release
// gets whatever script is still on the stack, so the caller decides how far it can go.
static bool serviceGuard()
{
    static uint32_t handledSeq;
    uint32_t seq = s_guardSeq.load(std::memory_order_acquire);
    if (seq == handledSeq)
        return false;
    handledSeq = seq;
    uint32_t before = inUse();
    OSTime start = OSGetSystemTime();
    if (s_release)
        s_release(MemoryLevel::Hard);
    wiiu_malloc_pool_trim();
    uint32_t after = inUse();
    bool held = !s_guardConfig.reserveMiB || wiiu_malloc_reserve(s_guardConfig.reserveMiB * kMiB);
    s_guardHandled.store(seq, std::memory_order_release);
    MiBText at = mib(s_guardAt.load(std::memory_order_relaxed)), freed = mib(before > after ? before - after : 0), now = mib(after);
    OSReport("memory: guard stop %u (%s at %u.%u MiB): freed %u.%u MiB in %u ms, %u.%u MiB in use, reserve %s\n", static_cast<unsigned>(seq),
        s_guardWhy.load(std::memory_order_relaxed) == static_cast<uint32_t>(MemoryStop::Reserve) ? "reserve" : "line", at.whole, at.tenth,
        freed.whole, freed.tenth, static_cast<unsigned>(OSTicksToMilliseconds(OSGetSystemTime() - start)), now.whole, now.tenth, held ? "held" : "not taken");
    if (s_exhaustedHandler)
        s_exhaustedHandler();
    return true;
}

void memoryWatchdogService()
{
    if (serviceGuard())
        return;
    uint32_t seq = s_requestSeq.load(std::memory_order_acquire);
    if (seq == s_handledSeq)
        return;
    s_handledSeq = seq;
    auto level = static_cast<MemoryLevel>(s_requestLevel.load(std::memory_order_relaxed));
    if (!s_release || level == MemoryLevel::None)
        return;
    uint32_t before = inUse();
    OSTime start = OSGetSystemTime();
    s_release(level);
    // Pool slabs the release left wholly free count as in use until trimmed.
    if (level == MemoryLevel::Hard)
        wiiu_malloc_pool_trim();
    uint32_t after = inUse();
    double ms = OSTicksToMicroseconds(OSGetSystemTime() - start) / 1000.0;
    uint32_t freed = before > after ? before - after : 0;
    s_lastFreed.store(freed, std::memory_order_relaxed);
    auto& count = level == MemoryLevel::Hard ? s_hardCount : s_softCount;
    count.store(count.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
    report(level, before, freed, ms);
    if (level != MemoryLevel::Hard)
        return;
    bool over = after >= s_config.hardMiB * kMiB;
    s_exhausted.store(over, std::memory_order_relaxed);
    if (!over)
        return;
    MiBText afterText = mib(after);
    OSReport("memory: exhausted, %u.%u MiB in use after a hard release, hard line %u MiB\n", afterText.whole, afterText.tenth, static_cast<unsigned>(s_config.hardMiB));
    if (s_exhaustedHandler)
        s_exhaustedHandler();
}

void memoryWatchdogCollected(uint64_t heapBytes)
{
    s_jsHeap.store(static_cast<uint32_t>(heapBytes), std::memory_order_relaxed);
    s_collections.store(s_collections.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
}

void memoryWatchdogCollectionStarted(uint64_t heapBytes)
{
    s_collectionHeapBefore.store(static_cast<uint32_t>(heapBytes), std::memory_order_relaxed);
    s_collectionStartTick.store(OSGetSystemTick(), std::memory_order_relaxed);
    s_collecting.store(true, std::memory_order_release);
}

void memoryWatchdogCollectionEnded(bool full, uint64_t heapBytes)
{
    if (!s_collecting.exchange(false, std::memory_order_acq_rel))
        return;
    uint32_t pauseMs = static_cast<uint32_t>(OSTicksToMilliseconds(static_cast<OSTime>(OSGetSystemTick() - s_collectionStartTick.load(std::memory_order_relaxed))));
    uint32_t total = s_collectionMillis.load(std::memory_order_relaxed) + pauseMs;
    s_collectionMillis.store(total, std::memory_order_relaxed);
    if (!s_gcLog.logs(pauseMs))
        return;
    CollectionReading reading { full, pauseMs, s_collectionHeapBefore.load(std::memory_order_relaxed), static_cast<uint32_t>(heapBytes), inUse(),
        s_collections.load(std::memory_order_relaxed), total };
    char line[192];
    formatCollectionLine(line, sizeof line, reading);
    OSReport("%s\n", line);
}

BreakdownWhy memoryWatchdogTakeBreakdownRequest()
{
    if (!s_breakdownWhy.load(std::memory_order_relaxed))
        return BreakdownWhy::None;
    return static_cast<BreakdownWhy>(s_breakdownWhy.exchange(0, std::memory_order_acq_rel));
}

void memoryWatchdogSetExhaustedHandler(void (*handler)())
{
    s_exhaustedHandler = handler;
}

void memoryGuardSetStop(void (*stop)())
{
    s_stopScript = stop;
}

uint32_t memoryGuardStops()
{
    return s_guardSeq.load(std::memory_order_relaxed);
}

uint32_t memoryWatchdogReleases(MemoryLevel level)
{
    if (level == MemoryLevel::Hard)
        return s_hardCount.load(std::memory_order_relaxed);
    return level == MemoryLevel::Soft ? s_softCount.load(std::memory_order_relaxed) : 0;
}

bool memoryWatchdogExhausted()
{
    return s_exhausted.load(std::memory_order_relaxed);
}

} // namespace Biscotti
