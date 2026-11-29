// Waits with a bound, for the release, the acquire and the exit, which must not wait forever. Each tries, sleeps
// 1 ms, and tries again until the bound runs out. Plain C++ with the clock and the sleep handed in,
// so the Mac can test it; joinWithin is the console's thread join on top.
//
// Provisional.

#pragma once

#include <cstdint>
#include <string>

#ifdef __WIIU__
#include <coreinit/debug.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <wiiucompat.h>
#endif

namespace Present {

// true once done() says so; false when ms ran out first.
template<typename Done, typename Now, typename Sleep>
bool waitWithin(Done done, unsigned ms, Now now, Sleep sleepOneMs)
{
    uint64_t start = now();
    for (;;) {
        if (done())
            return true;
        if (now() - start >= ms)
            return false;
        sleepOneMs();
    }
}

// waitWithin that goes on past windowMs, up to holdMs in all, with waiting(ms) at windowMs and
// then once a second. true once done() says so; false when holdMs ran out first.
template<typename Done, typename Now, typename Sleep, typename Waiting>
bool waitHolding(Done done, unsigned windowMs, unsigned holdMs, Now now, Sleep sleepOneMs, Waiting waiting)
{
    uint64_t start = now();
    uint64_t next = windowMs;
    for (;;) {
        if (done())
            return true;
        uint64_t waited = now() - start;
        if (waited >= holdMs)
            return false;
        if (waited >= next) {
            waiting(static_cast<unsigned>(waited));
            while (next <= waited)
                next += 1000;
        }
        sleepOneMs();
    }
}

// One step of a thread's exit: "<doing>..." before it and "<done> in N ms" after, so a stop that
// overstays names the step it's in.
template<typename Log, typename Now, typename Work>
void exitStep(Log log, Now now, const char* doing, const char* done, Work work)
{
    log(std::string(doing) + "...");
    uint64_t start = now();
    work();
    log(std::string(done) + " in " + std::to_string(now() - start) + " ms");
}

// What an app's exit gives its engine thread in all. Past this the process ends under it. ProcUI's
// callbacks run on their own thread while the main thread waits, and after the exit message the
// system waits for the process with no bound of its own.
constexpr unsigned kExitHoldMs = 30000;

// true once lock is held; false when ms ran out first, and lock isn't held.
template<typename Lock, typename Now, typename Sleep>
bool lockWithin(Lock& lock, unsigned ms, Now now, Sleep sleepOneMs)
{
    return waitWithin([&lock] { return lock.try_lock(); }, ms, now, sleepOneMs);
}

// Lets a line through the first time and then at most once every everyMs, counting the ones held
// back in between.
class LineLimit {
public:
    explicit LineLimit(unsigned everyMs)
        : m_everyMs(everyMs)
    {
    }

    // true when the line goes out now; heldBack is how many didn't since the last one that did.
    bool pass(uint64_t now, unsigned& heldBack)
    {
        if (m_sent && now - m_last < m_everyMs) {
            ++m_heldBack;
            return false;
        }
        heldBack = m_heldBack;
        m_heldBack = 0;
        m_last = now;
        m_sent = true;
        return true;
    }

private:
    unsigned m_everyMs;
    uint64_t m_last { 0 };
    unsigned m_heldBack { 0 };
    bool m_sent { false };
};

// lockWithin that reports a timeout through report(ms, heldBack), as limit lets it.
template<typename Lock, typename Now, typename Sleep, typename Report>
bool lockWithinOrReport(Lock& lock, unsigned ms, Now now, Sleep sleepOneMs, LineLimit& limit, Report report)
{
    if (lockWithin(lock, ms, now, sleepOneMs))
        return true;
    unsigned heldBack = 0;
    if (limit.pass(now(), heldBack))
        report(ms, heldBack);
    return false;
}

// For threads whose OSThread and stack are reused from one start to the next, each slot with a
// live flag that stays set while its thread may run. A slot whose thread has ended since is joined
// and freed here. true when every slot is free; false while a thread a bounded join left is still
// running, and its slot can't take a new one.
template<typename Slots, typename Ended, typename Join>
bool slotsFree(Slots& slots, Ended ended, Join join)
{
    bool free = true;
    for (auto& slot : slots) {
        if (!slot.live)
            continue;
        if (!ended(slot)) {
            free = false;
            continue;
        }
        join(slot);
        slot.live = false;
    }
    return free;
}

#ifdef __WIIU__
inline uint64_t consoleMs() { return OSTicksToMilliseconds(OSGetSystemTime()); }
inline void consoleSleepOneMs() { OSSleepTicks(OSMillisecondsToTicks(1)); }

// OSJoinThread with a bound, with an "exit:" line before and after. false when the thread is still
// running at the bound: it's left alone, and whatever it uses (its stack, its OSThread, what it
// draws on) has to stay put.
inline bool joinWithin(OSThread& thread, unsigned ms, const char* name)
{
    OSReport("exit: stopping the %s\n", name);
    uint64_t start = consoleMs();
    if (!waitWithin([&thread] { return OSIsThreadTerminated(&thread) != 0; }, ms, consoleMs, consoleSleepOneMs)) {
        const char* busy = wiiu_writer_busy();
        OSReport("exit: %s still running after %u ms, the SD card writer busy with %s for %u ms; the step it's in is the last "
                 "\"...\" line before this\n",
            name, ms, busy ? busy : "nothing", static_cast<unsigned>(wiiu_writer_job_ms()));
        return false;
    }
    OSJoinThread(&thread, nullptr);
    OSReport("exit: %s stopped in %u ms\n", name, static_cast<unsigned>(consoleMs() - start));
    return true;
}

// joinWithin that keeps waiting past windowMs, up to holdMs, with a line a second from windowMs on.
// Everything the thread can reach, sockets and the C library's tables included, stays up while
// it waits. false when the thread still runs at holdMs: it's left alone, as joinWithin leaves it.
inline bool joinHolding(OSThread& thread, unsigned windowMs, unsigned holdMs, const char* name)
{
    OSReport("exit: stopping the %s\n", name);
    uint64_t start = consoleMs();
    auto waiting = [&](unsigned ms) {
        const char* busy = wiiu_writer_busy();
        OSReport("exit: %s still running after %u ms, the SD card writer busy with %s for %u ms; the step it's in is the last "
                 "\"...\" line before this; waiting up to %u ms\n",
            name, ms, busy ? busy : "nothing", static_cast<unsigned>(wiiu_writer_job_ms()), holdMs);
    };
    if (!waitHolding([&thread] { return OSIsThreadTerminated(&thread) != 0; }, windowMs, holdMs, consoleMs, consoleSleepOneMs, waiting)) {
        OSReport("exit: %s still running after %u ms, the process ends under it\n", name, holdMs);
        return false;
    }
    OSJoinThread(&thread, nullptr);
    OSReport("exit: %s stopped in %u ms\n", name, static_cast<unsigned>(consoleMs() - start));
    return true;
}
#endif

} // namespace Present
