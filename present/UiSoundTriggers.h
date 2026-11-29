// When a UI button or scroll bar sound fires, apart from which sound each one is. A
// finger on a button gives Down as it lands, and Go as it lifts on the button or Cancel as it slid
// off. A scroll bar gives a click for each fixed distance scrolled and a sound on reaching an end.
// Plain C++ so the Mac checks run it.
//
// Internal.

#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <utility>

namespace Present {

// What one finger on one button makes, in the order it happens.
enum class PressEvent {
    None,
    Down,
    Cancel,
    Go,
};

class PressSounds {
public:
    // The finger lands, on a button that makes sounds or not. It can slide off for a Cancel unless it
    // landed on a row that a drag scrolls, where sliding off is how the scroll begins.
    PressEvent down(bool pressable, bool slides = true)
    {
        m_holding = pressable && slides;
        return pressable ? PressEvent::Down : PressEvent::None;
    }

    // The finger moves. Sliding off the button it holds is the one Cancel of the touch, and going
    // back on makes no sound.
    PressEvent move(bool onButton)
    {
        if (!m_holding || onButton)
            return PressEvent::None;
        m_holding = false;
        return PressEvent::Cancel;
    }

    // The finger lifts: Go on the button it holds, Cancel when it was off it and no move said so.
    PressEvent up(bool onButton)
    {
        bool held = std::exchange(m_holding, false);
        if (!held)
            return PressEvent::None;
        return onButton ? PressEvent::Go : PressEvent::Cancel;
    }

    bool holding() const { return m_holding; }

private:
    bool m_holding { false };
};

// The scroll clicks and end stops of the stock scroll bars. A click is one fixed distance of scroll
// from the last, and none comes within a few moves of the last. Arriving at either end plays its
// stop once, and staying there plays nothing.
class ScrollSounds {
public:
    enum class Event {
        None,
        Click,
        End,
    };

    // The stock distance, in GamePad pixels of the scrolled content, and the moves a click holds the next off for.
    static constexpr float kClickDistance = 48;
    static constexpr int kRest = 4;

    // A scroll begins at position, so the clicks count from there.
    void start(float position)
    {
        m_clicked = position;
        m_rest = 0;
    }

    // The scroll goes from before to position, in 0 to limit.
    Event move(float before, float position, float limit)
    {
        if (position == before)
            return Event::None;
        if (limit > 0 && ((position <= 0 && before > 0) || (position >= limit && before < limit))) {
            m_clicked = position;
            m_rest = kRest;
            return Event::End;
        }
        if (m_rest > 0) {
            --m_rest;
            return Event::None;
        }
        if (std::fabs(position - m_clicked) < kClickDistance)
            return Event::None;
        m_clicked = position;
        m_rest = kRest;
        return Event::Click;
    }

private:
    float m_clicked { 0 };
    int m_rest { 0 };
};

// Lets each event into the log once a second at most, by its number.
template<std::size_t Count>
class SoundLogGate {
public:
    bool allow(std::size_t event, double nowMs)
    {
        if (event >= Count)
            return false;
        if (m_last[event] >= 0 && nowMs - m_last[event] < 1000)
            return false;
        m_last[event] = nowMs;
        return true;
    }

private:
    std::array<double, Count> m_last = [] {
        std::array<double, Count> last { };
        last.fill(-1);
        return last;
    }();
};

} // namespace Present
