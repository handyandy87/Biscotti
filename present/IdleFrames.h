// Which frames draw when the screen lets unchanged frames go. A frame draws when the screen's
// change count moved since the frame before, when something on it moves by itself (a video, the
// keyboard, a pass, a page source), for kSettleFrames frames after either, and at least every
// kIdleRedrawMs. A frame that doesn't draw leaves the last one on both screens, since nothing swaps.
// Plain C++, so the Mac tests run it.
//
// Internal.

#pragma once

#include <cstdint>

namespace Present {

class IdleFrames {
public:
    static constexpr int kSettleFrames = 2;
    static constexpr double kIdleRedrawMs = 1000;

    // changes is the screen's change count as the frame starts, now in milliseconds.
    bool draw(uint32_t changes, bool moving, double now)
    {
        bool changed = changes != m_changes || moving;
        m_changes = changes;
        if (changed)
            m_settle = kSettleFrames;
        else if (m_settle > 0)
            --m_settle;
        else if (m_drawnAt >= 0 && now - m_drawnAt < kIdleRedrawMs) {
            ++m_skipped;
            return false;
        }
        m_drawnAt = now;
        return true;
    }

    // Frames let go since the last call.
    unsigned takeSkipped()
    {
        unsigned skipped = m_skipped;
        m_skipped = 0;
        return skipped;
    }

private:
    uint32_t m_changes { 0 };
    int m_settle { kSettleFrames };
    double m_drawnAt { -1 };
    unsigned m_skipped { 0 };
};

} // namespace Present
