// What a page's getVideoPlaybackQuality() reports, from the shown and dropped counts a backend
// keeps for its load. observe() takes those counts as they stand. A count that falls below the last
// one means the backend started over, so the last one carries on as the base and the totals never
// go down. dropped never reads above total, and reset() is for a new source.
//
// due() paces the log line: true once the interval has passed while a video plays.

#pragma once

#include <algorithm>
#include <cstdint>

namespace Media {

class FrameQuality {
public:
    struct Counts {
        uint32_t total { 0 };
        uint32_t dropped { 0 };
        uint32_t corrupted { 0 };
        uint32_t shown { 0 };
    };

    static constexpr double kLogInterval = 10;

    void reset() { *this = FrameQuality(); }

    void observe(uint32_t shown, uint32_t dropped)
    {
        if (shown < m_lastShown)
            m_shownBase += m_lastShown;
        if (dropped < m_lastDropped)
            m_droppedBase += m_lastDropped;
        m_lastShown = shown;
        m_lastDropped = dropped;
        uint64_t totalShown = static_cast<uint64_t>(m_shownBase) + shown;
        uint64_t totalDropped = static_cast<uint64_t>(m_droppedBase) + dropped;
        uint64_t total = totalShown + totalDropped;
        m_counts.shown = std::max(m_counts.shown, clamp(totalShown));
        m_counts.total = std::max(m_counts.total, clamp(total));
        m_counts.dropped = std::min(std::max(m_counts.dropped, clamp(totalDropped)), m_counts.total);
    }

    Counts counts() const { return m_counts; }

    bool due(double now, bool playing)
    {
        if (!playing) {
            m_loggedAt = -1;
            return false;
        }
        if (m_loggedAt < 0) {
            m_loggedAt = now;
            return false;
        }
        if (now - m_loggedAt < kLogInterval)
            return false;
        m_loggedAt = now;
        return true;
    }

private:
    static uint32_t clamp(uint64_t value) { return value > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(value); }

    uint32_t m_shownBase { 0 };
    uint32_t m_droppedBase { 0 };
    uint32_t m_lastShown { 0 };
    uint32_t m_lastDropped { 0 };
    double m_loggedAt { -1 };
    Counts m_counts;
};

} // namespace Media
