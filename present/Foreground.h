// ProcUI's release and acquire, as the changes an app's engine thread takes in order. The
// callbacks come on ProcUI's thread while the main thread sits in it for the HOME menu, and the
// page lives on the engine thread, so the callbacks queue and the engine thread takes. Plain C++,
// so the Mac can test it with a stand-in callback source.
//
// A release followed at once by an acquire gives the page both, in that order, since a page that
// pauses and closes sockets on hidden has to see the hidden to put them back on visible. A second
// release or acquire in a row says nothing new and queues nothing.
//
// Provisional.

#pragma once

#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <utility>

namespace Present {

class ForegroundEvents {
public:
    // The callbacks. Any thread.
    void released() { push(false); }
    void acquired() { push(true); }

    // The oldest change the engine thread hasn't taken, false for released and true for acquired,
    // or nothing when it's caught up.
    std::optional<bool> take()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        if (m_pending.empty())
            return std::nullopt;
        bool next = m_pending.front();
        m_pending.pop_front();
        return next;
    }

private:
    void push(bool foreground)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        if (foreground == m_last)
            return;
        m_last = foreground;
        m_pending.push_back(foreground);
    }

    std::mutex m_lock;
    std::deque<bool> m_pending;
    // The last change queued or taken, and the foreground the app starts in.
    bool m_last { true };
};

// An acquire that couldn't take back what it gave up at the release, tried again from the app's
// frames at most once every everyMs. A release drops it, since the next acquire tries anew.
class AcquireRetry {
public:
    explicit AcquireRetry(unsigned everyMs)
        : m_everyMs(everyMs)
    {
    }

    void failed(uint64_t now)
    {
        m_last = now;
        m_waiting = true;
    }

    // At an acquire that worked, a retry that worked, or a release. Safe from any thread.
    void reset()
    {
        m_waiting = false;
        m_tries = 0;
    }

    // true when a try goes now, which counts it.
    bool due(uint64_t now)
    {
        if (!m_waiting || now - m_last < m_everyMs)
            return false;
        m_last = now;
        ++m_tries;
        return true;
    }

    bool waiting() const { return m_waiting; }
    unsigned tries() const { return m_tries; }

private:
    unsigned m_everyMs;
    std::atomic<uint64_t> m_last { 0 };
    std::atomic<unsigned> m_tries { 0 };
    std::atomic<bool> m_waiting { false };
};

// What a component's ProcUI callbacks act on. ProcUI keeps a registration for the process and
// can't take one back, so the callbacks are registered once with no context and reach the object
// through this: set() once it's ready, clear() before it's destroyed. A callback runs under the
// lock, so clear() waits for one in progress, and one after it finds nothing.
template<typename T>
class ForegroundTarget {
public:
    // true the first time, when the caller registers its callbacks.
    bool set(T* target)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_target = target;
        return !std::exchange(m_registered, true);
    }

    // Only if target is the one set, so a later object's registration stays.
    void clear(T* target)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        if (m_target == target)
            m_target = nullptr;
    }

    // The callbacks: call(object) while one is set. false when there's none.
    template<typename Call>
    bool run(Call call)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        if (!m_target)
            return false;
        call(*m_target);
        return true;
    }

private:
    std::mutex m_lock;
    T* m_target { nullptr };
    bool m_registered { false };
};

} // namespace Present
