// Who a GamePad touch belongs to while the keys alone are up: the app above their top edge, the
// keys on them. A touch belongs to whoever had the spot it started on until the finger lifts, so
// a drag across the edge stays with its owner. No allocation, so it runs on every sample.
//
// With no edge, 0, every touch goes to the keys, which is how the keyboard takes the GamePad when
// there's no split.

#pragma once

#include <cstdint>

namespace Present {

class TouchSplit {
public:
    enum class Owner : uint8_t {
        // No finger down, and none lifted with this sample.
        None,
        App,
        Keys,
    };

    // One sample at x, y in GamePad pixels (854x480), top the keys' top edge or 0 for no split.
    // The sample that lifts the finger goes to the touch's owner too, so the app sees its own lift.
    Owner feed(bool touched, int x, int y, int top)
    {
        if (!touched) {
            Owner was = m_owner;
            m_owner = Owner::None;
            return was;
        }
        if (m_owner == Owner::None) {
            m_owner = top > 0 && y < top ? Owner::App : Owner::Keys;
            m_startX = x;
            m_startY = y;
            if (m_owner == Owner::App)
                ++m_appTouches;
            else
                ++m_keyTouches;
        }
        return m_owner;
    }

    // The touch down now, None while no finger is.
    Owner owner() const { return m_owner; }
    // Where it started.
    int startX() const { return m_startX; }
    int startY() const { return m_startY; }
    // Touches started since the start, for the log.
    uint32_t appTouches() const { return m_appTouches; }
    uint32_t keyTouches() const { return m_keyTouches; }

private:
    Owner m_owner { Owner::None };
    int m_startX { 0 };
    int m_startY { 0 };
    uint32_t m_appTouches { 0 };
    uint32_t m_keyTouches { 0 };
};

} // namespace Present
