// The gesture layer between GamePadInput's touches and a page that fills the app's screen, for the
// apps whose engine thread hands the page every touch: a drag scrolls the page at the finger, a tap
// is a press and a release where it went down, and a touch the page wants as the mouse (the app's
// rawAt, or an element with touch-action: none or data-gamepad-raw) stays the mouse.
//
// View is Biscotti::View, or a stand-in with the same pointer, scroll and wantsRawPointer for the
// Mac. Times are the GamePad events' ticks, ticksPerMs to a millisecond.
//
// Provisional.

#pragma once

#include "Biscotti.h"
#include "GamePadGestures.h"
#include "GamePadInput.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <utility>
#include <vector>

namespace Present {

template<typename View>
class PageGestures {
public:
    struct Options {
        // A Leave after each lift, so what the touch hovered lets go.
        bool leaveAfterUp { false };
        // Whether a touch that lands at x, y in view pixels is the page's mouse, for parts the app
        // knows of itself, like a video.
        std::function<bool(int x, int y)> rawAt;
        // Where the switches and, every 10 s with touches in them, the counts go.
        std::function<void(const char*)> log;
        // A line in the log for each drag once it and its glide are over.
        bool logDrags { false };
    };

    PageGestures(const GestureSettings& settings, double ticksPerMs, Options options = { })
        : m_layer(settings)
        , m_ticksPerMs(ticksPerMs)
        , m_options(std::move(options))
    {
        if (!m_options.log)
            return;
        char line[256];
        int used = snprintf(line, sizeof(line), "gestures: ");
        settings.describe(line + used, sizeof(line) - used);
        m_options.log(line);
    }

    // A touch event onto view, a width by height page that the GamePad shows at shown (a Screen's
    // pageRect). False for a button's event, which the app handles.
    template<typename Box>
    bool apply(const GamePadEvent& event, View& view, const Box& shown, int width, int height)
    {
        using Kind = GamePadEvent::Kind;
        if (event.kind != Kind::TouchDown && event.kind != Kind::TouchMove && event.kind != Kind::TouchUp)
            return false;
        double ms = event.time / m_ticksPerMs;
        if (!shown.width || !shown.height) {
            m_layer.cancel(ms, m_out);
            run(view, ms);
            return true;
        }
        m_shown = { shown.x, shown.y, shown.width, shown.height };
        m_width = width;
        m_height = height;
        switch (event.kind) {
        case Kind::TouchDown: {
            finishDrag();
            m_drag = { };
            m_drag.downAt = ms;
            m_drag.startX = event.x;
            m_drag.startY = event.y;
            m_scrollX = m_scrollY = 0;
            int x = viewX(event.x);
            int y = viewY(event.y);
            bool raw = m_layer.settings().dragScroll && ((m_options.rawAt && m_options.rawAt(x, y)) || view.wantsRawPointer(x, y));
            m_layer.down(event.x, event.y, ms, raw, m_out);
            break;
        }
        case Kind::TouchMove:
            m_layer.move(event.x, event.y, ms, m_out);
            break;
        default:
            if (m_drag.open) {
                m_drag.lifted = true;
                m_drag.liftAt = ms;
                m_drag.distance = std::hypot(event.x - m_drag.startX, event.y - m_drag.startY);
                m_drag.speed = std::hypot(event.speedX, event.speedY);
            }
            m_layer.up(ms, event.speedX, event.speedY, m_out);
            break;
        }
        run(view, ms);
        if (m_drag.open && m_drag.lifted && !m_drag.glided) {
            m_drag.glided = m_layer.gliding();
            if (!m_drag.glided)
                finishDrag();
        }
        return true;
    }

    // Once a loop pass at now, in ticks: a hold, and the glide.
    void step(View& view, int64_t now)
    {
        double ms = now / m_ticksPerMs;
        if (m_drag.open) {
            if (m_drag.passAt) {
                double gap = ms - m_drag.passAt;
                ++m_drag.passes;
                m_drag.passMs += gap;
                m_drag.longestPass = std::max(m_drag.longestPass, gap);
            }
            m_drag.passAt = ms;
        }
        m_layer.step(ms, m_out);
        run(view, ms);
        if (m_drag.open && m_drag.lifted && !m_layer.gliding())
            finishDrag();
        if (!m_options.log || ms - m_loggedAt < 10000)
            return;
        m_loggedAt = ms;
        auto& c = m_logCounts;
        if (!c.taps && !c.raw && !c.drags)
            return;
        char line[192];
        snprintf(line, sizeof(line), "gestures: 10 s: %d taps, %d drags, %d glides, %d scrolls (%d moved nothing), %d touches as the mouse", c.taps,
            c.drags, c.glides, c.scrolls, c.stuck, c.raw);
        m_options.log(line);
        c = { };
        m_stuckNoted = false;
    }

    // The touch is gone with no lift, the keyboard took it say.
    void cancel(View& view, int64_t now)
    {
        double ms = now / m_ticksPerMs;
        m_layer.cancel(ms, m_out);
        run(view, ms);
        finishDrag();
    }

    // How long the loop pass takes at least, in ms.
    int loopFloorMs() const { return m_layer.settings().loopFloorMs(m_layer.active()); }
    const GestureLayer& layer() const { return m_layer; }

    // What the layer has done since the last call, for the app's log.
    struct Counts {
        int taps { 0 };
        int raw { 0 };
        int drags { 0 };
        int glides { 0 };
        int scrolls { 0 };
        int stuck { 0 };
    };
    Counts takeCounts() { return std::exchange(m_counts, { }); }

private:
    int viewX(double x) const { return std::clamp(static_cast<int>((x - m_shown.x) * m_width / m_shown.width), 0, m_width - 1); }
    int viewY(double y) const { return std::clamp(static_cast<int>((y - m_shown.y) * m_height / m_shown.height), 0, m_height - 1); }

    void run(View& view, double now)
    {
        for (auto& gesture : m_out) {
            int x = viewX(gesture.x);
            int y = viewY(gesture.y);
            switch (gesture.kind) {
            case PageGesture::Kind::PointerDown:
                ++m_counts.raw;
                ++m_logCounts.raw;
                view.pointer(Biscotti::Pointer::Down, x, y);
                break;
            case PageGesture::Kind::PointerMove:
                view.pointer(Biscotti::Pointer::Move, x, y);
                break;
            case PageGesture::Kind::PointerUp:
                view.pointer(Biscotti::Pointer::Up, x, y);
                if (m_options.leaveAfterUp)
                    view.pointer(Biscotti::Pointer::Leave, x, y);
                break;
            case PageGesture::Kind::Tap:
                ++m_counts.taps;
                ++m_logCounts.taps;
                view.pointer(Biscotti::Pointer::Down, x, y);
                view.pointer(Biscotti::Pointer::Up, x, y);
                if (m_options.leaveAfterUp)
                    view.pointer(Biscotti::Pointer::Leave, x, y);
                break;
            case PageGesture::Kind::LongPress:
                break;
            case PageGesture::Kind::Scroll:
                scroll(view, gesture, x, y, now);
                break;
            }
        }
        m_out.clear();
    }

    // In view pixels, with what's under a whole pixel carried to the next.
    void scroll(View& view, const PageGesture& gesture, int x, int y, double now)
    {
        if (gesture.phase == PageGesture::Phase::Began) {
            ++m_counts.drags;
            ++m_logCounts.drags;
            m_drag.open = true;
        } else if (gesture.phase == PageGesture::Phase::Ended && m_layer.gliding()) {
            ++m_counts.glides;
            ++m_logCounts.glides;
        }
        m_scrollX += gesture.dx * m_width / m_shown.width;
        m_scrollY += gesture.dy * m_height / m_shown.height;
        int dx = static_cast<int>(m_scrollX);
        int dy = static_cast<int>(m_scrollY);
        m_scrollX -= dx;
        m_scrollY -= dy;
        if (!dx && !dy)
            return;
        ++m_counts.scrolls;
        ++m_logCounts.scrolls;
        bool momentum = gesture.phase == PageGesture::Phase::Momentum;
        if (m_drag.open) {
            ++(momentum ? m_drag.glideScrolls : m_drag.scrolls);
            if (momentum)
                m_drag.glidePx += std::hypot(dx, dy);
            else
                m_drag.biggest = std::max(m_drag.biggest, std::max(std::abs(dx), std::abs(dy)));
        }
        bool moved;
        // The layer's phases are Biscotti's less its None.
        if (m_layer.settings().wheelAtTouch)
            moved = view.scroll(dx, dy, { x, y, static_cast<Biscotti::ScrollPhase>(static_cast<int>(gesture.phase) + 1), std::max(0.0, now - gesture.time) });
        else
            moved = view.scroll(dx, dy);
        if (moved && m_drag.open)
            ++(momentum ? m_drag.glideMoved : m_drag.moved);
        if (!moved) {
            ++m_counts.stuck;
            ++m_logCounts.stuck;
            if (m_options.log && !m_stuckNoted) {
                m_stuckNoted = true;
                char line[160];
                snprintf(line, sizeof(line), "gestures: a scroll moved nothing: %d,%d at %d,%d, phase %d, %s", dx, dy, x, y,
                    static_cast<int>(gesture.phase), m_layer.gliding() ? "gliding" : "dragging");
                m_options.log(line);
            }
            std::vector<PageGesture> ended;
            m_layer.blocked(dx != 0, dy != 0, now, ended);
        }
    }

    // The drag's line: distance in GamePad pixels, scroll sizes in view pixels, and the gaps between
    // loop passes from the touch to the glide's end, which is about the page's frame time.
    void finishDrag()
    {
        if (!m_drag.open)
            return;
        Drag d = std::exchange(m_drag, { });
        if (!m_options.logDrags || !m_options.log)
            return;
        char glide[96] = "glide no";
        if (d.glided)
            snprintf(glide, sizeof(glide), "glide yes %.0f px, %d scrolls moved %d", d.glidePx, d.glideScrolls, d.glideMoved);
        char line[320];
        snprintf(line, sizeof(line), "gestures: drag of %.0f px in %.0f ms, lift %.1f px/frame, %s, %d drag scrolls moved %d, biggest step %d px, "
            "loop passes %d, longest %.0f ms, mean %.0f ms", d.distance, d.liftAt - d.downAt, d.speed, glide, d.scrolls, d.moved, d.biggest,
            d.passes, d.longestPass, d.passes ? d.passMs / d.passes : 0.0);
        m_options.log(line);
    }

    struct Drag {
        bool open { false };
        bool lifted { false };
        bool glided { false };
        double downAt { 0 };
        double liftAt { 0 };
        double startX { 0 };
        double startY { 0 };
        double distance { 0 };
        double speed { 0 };
        int scrolls { 0 };
        int moved { 0 };
        int glideScrolls { 0 };
        int glideMoved { 0 };
        double glidePx { 0 };
        int biggest { 0 };
        int passes { 0 };
        double passAt { 0 };
        double passMs { 0 };
        double longestPass { 0 };
    };

    GestureLayer m_layer;
    double m_ticksPerMs;
    Options m_options;
    std::vector<PageGesture> m_out;
    struct Shown {
        int x { 0 };
        int y { 0 };
        int width { 1 };
        int height { 1 };
    };
    Shown m_shown;
    int m_width { 1 };
    int m_height { 1 };
    double m_scrollX { 0 };
    double m_scrollY { 0 };
    Counts m_counts;
    Counts m_logCounts;
    double m_loggedAt { 0 };
    bool m_stuckNoted { false };
    Drag m_drag;
};

} // namespace Present
