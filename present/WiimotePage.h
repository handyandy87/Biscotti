// WiimoteInput's events driving a Biscotti View, the Wii Remote's twin of GamePadPage. Each engine loop
// the app hands it what the remotes did since the last one:
//   - pointer moves become View::pointer moves at the last place in the loop, in the view's pixels,
//     and a click (A or 2 let go without moving) a move, a down and an up where it went down;
//   - a drag with A held becomes View::scroll;
//   - presses, releases and repeats come back as the GamePad buttons they stand for (Select is A,
//     Back is B and so on, kWiimotePadButtons), for the app to send through its own GamePad path, so
//     a Pro Controller or a remote in focus mode does what the GamePad does in that app;
//   - focus mode and a hidden hand send a pointer leave, so the page's hover lets go;
//   - after a move, what's pressable under the hand goes to the source's hover(), which pulses the
//     motor. A new target counts once it has been the answer on two checks, kHoverDwell later, and the
//     pointer is kHoverSlop pixels from the last place the old one answered, so an edge doesn't buzz;
//   - every press, scroll and move counts as activity for the idle screensaver, and the press that
//     ends the screensaver goes no further, as the GamePad's doesn't.
// Nothing of the console's in it: View and Source are templates, so the Mac runs it with fakes.

#pragma once

#include "Biscotti.h"
#include "GamePadControls.h"
#include "Idle.h"
#include "WiimoteLogic.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

namespace Present {

// A hover change waits for the pointer to be this many pixels (in the view's) from the last place the
// old target answered, in either axis, and for its new target to have held this long.
constexpr int kHoverSlop = 4;
constexpr int64_t kHoverDwell = 80000;

// The GamePad button each action stands for, 0 for none.
inline uint32_t wiimotePadButton(WiimoteAction action)
{
    using A = WiimoteAction;
    switch (action) {
    case A::Up: return PadButton::Up;
    case A::Down: return PadButton::Down;
    case A::Left: return PadButton::Left;
    case A::Right: return PadButton::Right;
    case A::Select: return PadButton::A;
    case A::Back: return PadButton::B;
    case A::PlayPause: return PadButton::Plus;
    case A::Info: return PadButton::Minus;
    case A::Red: return PadButton::X;
    case A::Green: return PadButton::Y;
    case A::Yellow: return PadButton::StickL;
    case A::Blue: return PadButton::StickR;
    case A::PageUp: return PadButton::L;
    case A::PageDown: return PadButton::R;
    case A::Rewind: return PadButton::L;
    case A::FastForward: return PadButton::R;
    case A::PrevItem: return PadButton::ZL;
    case A::NextItem: return PadButton::ZR;
    case A::Search: return PadButton::Y;
    case A::Home: return PadButton::ZL;
    case A::End: return PadButton::ZR;
    case A::None: break;
    }
    return 0;
}

// A GamePad button edge that came from a remote.
struct WiimotePadPress {
    PadEdge edge { PadEdge::Press };
    uint32_t button { 0 };
    uint8_t channel { 0 };
    WiimoteKind device { WiimoteKind::None };
};

// Counts since the last takeCounts(), for the app's log.
struct WiimotePageCounts {
    unsigned events { 0 };
    unsigned moves { 0 };
    unsigned movesSent { 0 };
    unsigned clicks { 0 };
    unsigned scrolls { 0 };
    unsigned presses { 0 };
    unsigned hovers { 0 };
    unsigned edgeHeld { 0 };
    unsigned leaves { 0 };
    unsigned swallowed { 0 };
    unsigned connects { 0 };
    unsigned drops { 0 };
};

template<typename View, typename Source>
class WiimotePageMap {
public:
    explicit WiimotePageMap(Source& source)
        : m_source(source)
    {
    }

    // The clock for the hover dwell, microseconds. The steady clock until set; the Mac tests set theirs.
    void setClock(std::function<int64_t()> clock) { m_clock = std::move(clock); }
    // The idle manager whose screensaver remote input ends, or nullptr.
    void setIdle(IdleManager* idle) { m_idle = idle; }
    // Off sends nothing but the button presses, for an app that draws its own pointer screens.
    void setPointerToPage(bool on) { m_pointerToPage = on; }
    // Off leaves clicks and scrolls to the app, in appEvents(), for an app with its own tap and
    // scroll paths. Moves, leaves and hover still go to the view.
    void setClicksToPage(bool on) { m_clicksToPage = on; }
    // Where the view sits on the TV, 0 to 1 across and down. The whole TV until set.
    void setPicture(float left, float top, float width, float height)
    {
        if (!(width > 0) || !(height > 0))
            return;
        m_left = left;
        m_top = top;
        m_spanX = width;
        m_spanY = height;
    }

    // events in order, the view's size in pixels, and swallow while something else (the calibration
    // screen) has the remotes. Button edges go onto presses.
    void apply(View& view, const std::vector<WiimoteEvent>& events, int width, int height, bool swallow,
        std::vector<WiimotePadPress>& presses)
    {
        m_width = width;
        m_height = height;
        m_appEvents.clear();
        bool moved = false;
        for (const WiimoteEvent& e : events) {
            ++m_counts.events;
            if (swallow) {
                ++m_counts.swallowed;
                continue;
            }
            switch (e.kind) {
            case WiimoteEvent::Kind::Connect:
                ++m_counts.connects;
                break;
            case WiimoteEvent::Kind::Disconnect:
                ++m_counts.drops;
                break;
            case WiimoteEvent::Kind::PointerMove:
                ++m_counts.moves;
                if (m_idle)
                    m_idle->wiimotePointer(e.x, e.y);
                m_pending = true;
                m_x = e.x;
                m_y = e.y;
                moved = true;
                break;
            case WiimoteEvent::Kind::PointerDown:
            case WiimoteEvent::Kind::PointerUp:
                // The up of a click whose down woke the screensaver goes with it.
                if (e.kind == WiimoteEvent::Kind::PointerUp && m_clickSwallowed) {
                    m_clickSwallowed = false;
                    ++m_counts.swallowed;
                    break;
                }
                if (wakes()) {
                    m_clickSwallowed = e.kind == WiimoteEvent::Kind::PointerDown;
                    ++m_counts.swallowed;
                    break;
                }
                if (!m_pointerToPage)
                    break;
                if (!m_clicksToPage) {
                    // The app clicks where it went down, so the hover follows it there.
                    m_pending = true;
                    m_x = e.x;
                    m_y = e.y;
                    if (e.kind == WiimoteEvent::Kind::PointerUp) {
                        m_appEvents.push_back(e);
                        ++m_counts.clicks;
                    }
                    break;
                }
                // A move there first, unless the last one sent is already there.
                if (!m_inside || px(e.x) != m_sentX || py(e.y) != m_sentY)
                    m_pending = true;
                m_x = e.x;
                m_y = e.y;
                flushMove(view);
                view.pointer(e.kind == WiimoteEvent::Kind::PointerDown ? Biscotti::Pointer::Down : Biscotti::Pointer::Up, px(e.x), py(e.y));
                if (e.kind == WiimoteEvent::Kind::PointerUp)
                    ++m_counts.clicks;
                break;
            case WiimoteEvent::Kind::PointerHide:
                m_pending = false;
                leave(view);
                break;
            case WiimoteEvent::Kind::Mode:
                if (!e.pointer) {
                    m_pending = false;
                    leave(view);
                }
                break;
            case WiimoteEvent::Kind::Scroll: {
                if (wakes()) {
                    ++m_counts.swallowed;
                    break;
                }
                if (!m_pointerToPage)
                    break;
                if (!m_clicksToPage) {
                    m_appEvents.push_back(e);
                    ++m_counts.scrolls;
                    break;
                }
                flushMove(view);
                // The logic's pixels are a 1280x720 page's.
                int dx = static_cast<int>(e.dx * m_width / 1280);
                int dy = static_cast<int>(e.dy * m_height / 720);
                if (dx || dy) {
                    view.scroll(dx, dy);
                    ++m_counts.scrolls;
                }
                break;
            }
            case WiimoteEvent::Kind::Press:
            case WiimoteEvent::Kind::Release:
            case WiimoteEvent::Kind::Repeat: {
                uint32_t button = wiimotePadButton(e.action);
                if (!button)
                    break;
                if (e.kind == WiimoteEvent::Kind::Press) {
                    if (wakes()) {
                        m_swallowedButtons |= button;
                        ++m_counts.swallowed;
                        break;
                    }
                } else if (m_swallowedButtons & button) {
                    if (e.kind == WiimoteEvent::Kind::Release)
                        m_swallowedButtons &= ~button;
                    break;
                }
                WiimotePadPress press;
                press.edge = e.kind == WiimoteEvent::Kind::Press ? PadEdge::Press
                    : e.kind == WiimoteEvent::Kind::Release      ? PadEdge::Release
                                                                 : PadEdge::Repeat;
                press.button = button;
                press.channel = e.channel;
                press.device = e.device;
                presses.push_back(press);
                if (e.kind == WiimoteEvent::Kind::Press)
                    ++m_counts.presses;
                break;
            }
            default:
                break;
            }
        }
        if (!m_pointerToPage)
            return;
        flushMove(view);
        hoverCheck(view, moved);
    }

    WiimotePageCounts takeCounts()
    {
        WiimotePageCounts counts = m_counts;
        m_counts = { };
        return counts;
    }

    // The pointer's last place in the view's pixels, and whether one has been sent since the last leave.
    bool lastPointer(int& x, int& y) const
    {
        x = px(m_x);
        y = py(m_y);
        return m_inside;
    }

    // A point 0 to 1 across the TV in the view's pixels, held to its edges. False when it's off the view.
    bool toView(float x, float y, int& viewX, int& viewY) const
    {
        viewX = px(x);
        viewY = py(y);
        float u = (x - m_left) / m_spanX, v = (y - m_top) / m_spanY;
        return u >= 0 && u <= 1 && v >= 0 && v <= 1;
    }

    // The clicks (their PointerUp) and scrolls apply() left to the app this loop, oldest first.
    const std::vector<WiimoteEvent>& appEvents() const { return m_appEvents; }

private:
    int px(float x) const
    {
        float u = (x - m_left) / m_spanX;
        int v = static_cast<int>(u * static_cast<float>(m_width - 1) + 0.5f);
        return v < 0 ? 0 : v >= m_width ? m_width - 1 : v;
    }
    int py(float y) const
    {
        float u = (y - m_top) / m_spanY;
        int v = static_cast<int>(u * static_cast<float>(m_height - 1) + 0.5f);
        return v < 0 ? 0 : v >= m_height ? m_height - 1 : v;
    }

    // A press, scroll or click that ends the screensaver ends there.
    bool wakes()
    {
        if (!m_idle)
            return false;
        bool up = m_idle->state() == IdleState::Screensaver;
        m_idle->wiimotePress();
        return up;
    }

    void flushMove(View& view)
    {
        if (!m_pending || m_width <= 0 || m_height <= 0)
            return;
        m_pending = false;
        m_sentX = px(m_x);
        m_sentY = py(m_y);
        view.pointer(Biscotti::Pointer::Move, m_sentX, m_sentY);
        m_inside = true;
        ++m_counts.movesSent;
    }

    void leave(View& view)
    {
        if (!m_inside)
            return;
        m_inside = false;
        view.pointer(Biscotti::Pointer::Leave, -1, -1);
        ++m_counts.leaves;
        setHover(0);
        m_hoverKnown = false;
        m_candidate = 0;
        m_seen = 0;
    }

    void hoverCheck(View& view, bool moved)
    {
        if (!m_inside)
            return;
        // Checked after a move, and every loop while a new target is waiting to settle.
        if (!moved && !m_seen)
            return;
        int x = px(m_x), y = py(m_y);
        uint32_t target = static_cast<uint32_t>(view.pressableAt(x, y));
        if (target == m_hover) {
            m_hoverKnown = true;
            m_anchorX = x;
            m_anchorY = y;
            m_candidate = target;
            m_seen = 0;
            return;
        }
        // Still within a few pixels of where the old target answered: an edge, not a move.
        if (m_hoverKnown && std::abs(x - m_anchorX) < kHoverSlop && std::abs(y - m_anchorY) < kHoverSlop) {
            m_candidate = m_hover;
            m_seen = 0;
            ++m_counts.edgeHeld;
            return;
        }
        int64_t now = clockNow();
        if (target != m_candidate) {
            m_candidate = target;
            m_seen = 1;
            m_since = now;
            return;
        }
        ++m_seen;
        if (m_seen < 2 || now - m_since < kHoverDwell)
            return;
        m_seen = 0;
        setHover(target);
        m_anchorX = x;
        m_anchorY = y;
    }

    int64_t clockNow() const
    {
        if (m_clock)
            return m_clock();
        return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    void setHover(uint32_t target)
    {
        if (target == m_hover)
            return;
        m_hover = target;
        m_hoverKnown = true;
        m_source.hover(target);
        ++m_counts.hovers;
    }

    Source& m_source;
    IdleManager* m_idle { nullptr };
    bool m_pointerToPage { true };
    bool m_clicksToPage { true };
    float m_left { 0 };
    float m_top { 0 };
    float m_spanX { 1 };
    float m_spanY { 1 };
    std::vector<WiimoteEvent> m_appEvents;
    int m_width { 1280 };
    int m_height { 720 };
    float m_x { 0 };
    float m_y { 0 };
    bool m_pending { false };
    bool m_inside { false };
    int m_sentX { -1 };
    int m_sentY { -1 };
    uint32_t m_hover { 0 };
    uint32_t m_candidate { 0 };
    int m_seen { 0 };
    int64_t m_since { 0 };
    int m_anchorX { 0 };
    int m_anchorY { 0 };
    bool m_hoverKnown { false };
    std::function<int64_t()> m_clock;
    uint32_t m_swallowedButtons { 0 };
    bool m_clickSwallowed { false };
    WiimotePageCounts m_counts;
};

// One log line of counts, empty when nothing happened.
inline std::string wiimotePageCountsLine(const WiimotePageCounts& c)
{
    if (!c.events)
        return { };
    char line[240];
    std::snprintf(line, sizeof line,
        "WiimoteInput: %u events, %u moves (%u to the page), %u clicks, %u scrolls, %u presses, %u hover changes (%u held at an edge), %u leaves, "
        "%u swallowed, %u connects, %u drops",
        c.events, c.moves, c.movesSent, c.clicks, c.scrolls, c.presses, c.hovers, c.edgeHeld, c.leaves, c.swallowed, c.connects, c.drops);
    return line;
}

} // namespace Present
