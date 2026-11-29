// A gate for the loops that only matter while the app has the foreground: the Wii Remote and GamePad
// reader threads. ProcUI's release closes it and its acquire opens it. A loop asks wait() at the top
// of each pass, and while the gate is closed that blocks, so the thread makes no passes and wakes
// nothing until the app is back. quit() lets every waiter out for good.
//
// With parking off (PRESENT_PARK=0) wait() never blocks and counts each pass made while closed, so
// the console can compare the two. open() says how long the gate was closed and how many passes ran
// in that time, which is 0 or close to it with parking on.
//
// Plain C++, so the Mac tests it with threads of its own.
//
// Provisional.

#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace Present {

// PRESENT_PARK from env.txt: parking is on unless it's 0 or off.
inline bool parkWanted(const char* value)
{
    return !value || (strcmp(value, "0") && strcmp(value, "off"));
}

inline bool parkWantedFromEnv()
{
    return parkWanted(getenv("PRESENT_PARK"));
}

class ParkGate {
public:
    // What open() found out about the time the gate was closed.
    struct Away {
        // False when the gate was already open.
        bool was { false };
        int64_t ms { 0 };
        uint64_t passes { 0 };
    };

    explicit ParkGate(bool park = true)
        : m_park(park)
    {
    }

    // Before the threads start: open or closed, parking on or off, nothing counted.
    void reset(bool open, bool park)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_closed = !open;
        m_park = park;
        m_quit = false;
        m_passes = 0;
        m_closedAt = Clock::now();
    }

    // ProcUI's release, any thread.
    void close()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        if (m_closed)
            return;
        m_closed = true;
        m_passes = 0;
        m_closedAt = Clock::now();
    }

    // ProcUI's acquire, any thread.
    Away open()
    {
        Away away;
        {
            std::lock_guard<std::mutex> locker(m_lock);
            if (!m_closed)
                return away;
            m_closed = false;
            away.was = true;
            away.ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - m_closedAt).count();
            away.passes = m_passes;
        }
        m_wake.notify_all();
        return away;
    }

    // The loop is over. A waiter comes back with false, now and on every later call.
    void quit()
    {
        {
            std::lock_guard<std::mutex> locker(m_lock);
            m_quit = true;
        }
        m_wake.notify_all();
    }

    // The top of a pass. False once quit() was called. While the gate is closed it blocks until
    // open() or quit(), or with parking off it counts the pass and goes on.
    bool wait()
    {
        std::unique_lock<std::mutex> locker(m_lock);
        if (m_quit)
            return false;
        if (!m_closed)
            return true;
        if (!m_park) {
            ++m_passes;
            return true;
        }
        m_wake.wait(locker, [this] { return !m_closed || m_quit; });
        return !m_quit;
    }

    bool parking() const
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_park;
    }

private:
    using Clock = std::chrono::steady_clock;

    mutable std::mutex m_lock;
    std::condition_variable m_wake;
    bool m_park { true };
    bool m_closed { false };
    bool m_quit { false };
    uint64_t m_passes { 0 };
    Clock::time_point m_closedAt { Clock::now() };
};

} // namespace Present
