// The loads WebResourceLoadScheduler lets run at once across every host, and the line of loads
// waiting for one of those slots. The stock browser runs 8 transfers at once, all hosts together.
// Only the HTTP hosts' loads come through here: sync XHR never reaches the scheduler, and the
// non-HTTP host keeps its own rules. Plain C++ so the Mac can test it. One thread only.

#pragma once

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <vector>

namespace Biscotti {

template<typename Load>
class LoadBudget {
public:
    static constexpr unsigned kStockLimit = 8;

    explicit LoadBudget(unsigned limit = kStockLimit)
        : m_limit(limit)
    {
    }

    // 0 lets every waiting load run. A lower limit stops new starts until enough loads end; a
    // higher one takes effect on the next serve.
    void setLimit(unsigned limit) { m_limit = limit; }
    unsigned limit() const { return m_limit; }

    unsigned running() const { return m_running.size(); }
    unsigned waiting() const { return m_waiting.size(); }
    bool hasRoom() const { return !m_limit || m_running.size() < m_limit; }
    bool isRunning(Load load) const { return std::find(m_running.begin(), m_running.end(), load) != m_running.end(); }
    bool isWaiting(Load load) const { return findWaiting(load) != m_waiting.end(); }

    // The most loads running at once since the last call.
    unsigned takePeak()
    {
        unsigned peak = m_peak;
        m_peak = running();
        return peak;
    }

    // A load joins the end of the line. A higher priority goes ahead of a lower one.
    void wait(Load load, int priority)
    {
        m_waiting.push_back({ load, priority });
    }

    // A load that finished, failed or got canceled, running or still waiting, leaves. Returns
    // whether it held a slot.
    bool release(Load load)
    {
        auto running = std::find(m_running.begin(), m_running.end(), load);
        if (running != m_running.end()) {
            m_running.erase(running);
            return true;
        }
        auto waiting = findWaiting(load);
        if (waiting != m_waiting.end())
            m_waiting.erase(waiting);
        return false;
    }

    // Starts waiting loads while there's room: the highest priority first, and the one that has
    // waited longest of those. Loads under minimumPriority stay in line. canStart(load) says whether
    // its host lets it go now; one it holds keeps its place. start(load) gets each load taken, which
    // counts as running before the call, so start can end it or queue more. Returns how many started.
    template<typename CanStart, typename Start>
    unsigned serve(int minimumPriority, CanStart&& canStart, Start&& start)
    {
        unsigned started = 0;
        while (hasRoom()) {
            auto next = pick(minimumPriority, canStart);
            if (next == m_waiting.end())
                break;
            Load load = next->load;
            m_waiting.erase(next);
            m_running.push_back(load);
            m_peak = std::max<unsigned>(m_peak, m_running.size());
            ++started;
            start(load);
        }
        return started;
    }

    // Starts this one waiting load and no other, when there's room, its host lets it go, and no load
    // that could start has a higher priority. Returns whether it started.
    template<typename CanStart, typename Start>
    bool serveOne(Load load, CanStart&& canStart, Start&& start)
    {
        auto waiting = std::find_if(m_waiting.begin(), m_waiting.end(), [&](const Waiting& entry) { return entry.load == load; });
        if (waiting == m_waiting.end() || !hasRoom())
            return false;
        int priority = waiting->priority;
        if (pick(priority + 1, canStart) != m_waiting.end() || !canStart(load))
            return false;
        m_waiting.erase(waiting);
        m_running.push_back(load);
        m_peak = std::max<unsigned>(m_peak, m_running.size());
        start(load);
        return true;
    }

private:
    struct Waiting {
        Load load;
        int priority;
    };

    typename std::vector<Waiting>::const_iterator findWaiting(Load load) const
    {
        return std::find_if(m_waiting.begin(), m_waiting.end(), [&](const Waiting& entry) { return entry.load == load; });
    }

    // m_waiting is in arrival order, so the first load that can start at the top priority is it.
    template<typename CanStart>
    typename std::vector<Waiting>::iterator pick(int minimumPriority, CanStart& canStart)
    {
        auto best = m_waiting.end();
        for (auto it = m_waiting.begin(); it != m_waiting.end(); ++it) {
            if (it->priority < minimumPriority)
                continue;
            if (best != m_waiting.end() && it->priority <= best->priority)
                continue;
            if (canStart(it->load))
                best = it;
        }
        return best;
    }

    unsigned m_limit;
    unsigned m_peak { 0 };
    std::vector<Load> m_running;
    std::vector<Waiting> m_waiting;
};

// A count from the environment: a whole number, 0 or more, with nothing after it but spaces. No
// value, an empty one or anything else gives fallback, so a typo doesn't turn into 0.
inline unsigned environmentCount(const char* value, unsigned fallback)
{
    if (!value)
        return fallback;
    char* end = nullptr;
    long count = strtol(value, &end, 10);
    if (end == value || count < 0 || count > 0xffff)
        return fallback;
    while (isspace(static_cast<unsigned char>(*end)))
        ++end;
    return *end ? fallback : static_cast<unsigned>(count);
}

}
