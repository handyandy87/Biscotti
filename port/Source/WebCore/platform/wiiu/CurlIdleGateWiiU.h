// What the curl thread sleeps on while nothing is running and nothing is queued. curl here has no
// socketpair, so a poll can't be cut short and the thread polls every 10 ms while a transfer runs.
// With no transfer there's nothing for the poll to wait for, so the thread sleeps here until work is
// queued or it is asked to stop.
//
// The thread reads ticket() before it looks for work and calls sleepSince(ticket) once it finds
// none. Whoever queues work calls wake() after queueing it. A wake() between the ticket and the
// sleep makes the sleep return at once, so the thread can't sleep through work. A pass the wake()
// came too late for finds the work already taken, and the thread loops once more and sleeps again.
//
// Counts what the sleeping saves and says it in a line the thread prints every ten seconds or so.
// Plain C++, so the Mac test checks it with threads of its own.

#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <string>

namespace WebCore {

class CurlIdleGate {
public:
    // The seconds between lines. The test shortens it.
    explicit CurlIdleGate(double lineSeconds = 10)
        : m_lineSeconds(lineSeconds)
    {
    }

    unsigned ticket()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_wakes;
    }

    // Any thread, after work is queued or the thread should stop.
    void wake()
    {
        {
            std::lock_guard<std::mutex> locker(m_lock);
            ++m_wakes;
        }
        m_wake.notify_one();
    }

    // The curl thread. Returns once wake() has been called since the ticket was read.
    void sleepSince(unsigned ticket)
    {
        std::unique_lock<std::mutex> locker(m_lock);
        auto start = Clock::now();
        ++m_sleeps;
        bool slept = m_wakes == ticket;
        m_wake.wait(locker, [&] { return m_wakes != ticket; });
        if (slept) {
            ++m_wokeForWork;
            m_asleep += Clock::now() - start;
        }
    }

    // The curl thread, once for each poll it makes while a transfer runs.
    void busyPoll()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        ++m_busyPolls;
    }

    // The curl thread. A line once ten seconds have gone by since the last one and something was
    // counted in them, with the counts starting over, and nothing otherwise. openStreams is how many
    // WebSocket streams are open; they run on the stream thread, which the gate doesn't touch.
    std::string takeLine(unsigned openStreams = 0)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        auto now = Clock::now();
        if (m_windowStart == Clock::time_point())
            m_windowStart = now;
        double span = std::chrono::duration<double>(now - m_windowStart).count();
        if (span < m_lineSeconds || (!m_sleeps && !m_busyPolls))
            return std::string();
        char line[200];
        std::snprintf(line, sizeof line, "curl: %u idle waits, %.0f ms asleep in %.1f s, %u woke for work, %u polls while busy, %u streams open\n",
            m_sleeps, std::chrono::duration<double, std::milli>(m_asleep).count(), span, m_wokeForWork, m_busyPolls, openStreams);
        m_windowStart = now;
        m_sleeps = m_wokeForWork = m_busyPolls = 0;
        m_asleep = Clock::duration::zero();
        return line;
    }

private:
    using Clock = std::chrono::steady_clock;

    std::mutex m_lock;
    std::condition_variable m_wake;
    double m_lineSeconds;
    unsigned m_wakes { 0 };
    unsigned m_sleeps { 0 };
    unsigned m_wokeForWork { 0 };
    unsigned m_busyPolls { 0 };
    Clock::duration m_asleep { Clock::duration::zero() };
    Clock::time_point m_windowStart;
};

} // namespace WebCore
