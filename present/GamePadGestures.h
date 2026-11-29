// What a finger on the GamePad's screen means for a page, the stock browser's way: a touch that
// stays within the slop and lifts is a tap at the point it went down, one held still is a long press,
// and one that goes past the slop drags the page, content following the finger, then glides on as it
// lifts. Plain C++ on a clock the caller gives, in milliseconds, so the Mac tests drive it.
//
// The parts stand alone too, for an app that routes touches itself (Biscotti Web): LongPress, DoubleTap,
// AxisLock, Glide, IndicatorFade and PressMotion. GestureLayer puts them together for an app whose
// whole screen is a page. Coordinates are GamePad pixels, 854x480.
//
// Internal.

#pragma once

#include "TouchVelocity.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <vector>

namespace Present {

// The stock browser keeps a tap through 12 px of wobble and drags at 14, on either axis.
constexpr int kTapSlop = 13;
// Its page hold opens the menu between 500 ms (still a tap) and 550 ms.
constexpr double kLongPressMs = 525;
// Two taps zoom at a 250 ms gap and 30 px apart, and not at 300 ms and 40 px.
constexpr double kDoubleTapMs = 250;
constexpr int kDoubleTapPx = 30;
constexpr double kGestureFramesPerMs = 60 / 1000.0;

// env.txt's switches for the layer, every app.
struct GestureSettings {
    // GAMEPAD_DRAG_SCROLL: 0 hands every touch to the page as mouse events, as before the layer.
    bool dragScroll { true };
    // GAMEPAD_AXIS_LOCK: a drag stays on the axis it starts along. Its first move past the slop
    // goes more than axisLockRatio times as far along one axis as across it, with less than the
    // slop across, which is Chromium's snap scroll (38.7 degrees off the axis at 1.25).
    bool axisLock { true };
    double axisLockRatio { 1.25 };
    // GAMEPAD_SCROLL_INDICATORS: the scroll indicators' fade, for the apps that draw them.
    bool indicators { true };
    // GAMEPAD_WHEEL_AT_TOUCH: the wheel goes to the finger, so an inner scroller under it moves.
    bool wheelAtTouch { true };
    // GAMEPAD_BUSY_LOOP_MS: the engine loop's floor while a finger is down or a glide runs. 0
    // keeps the 33 ms floor throughout.
    double busyLoopMs { 16 };
    // GAMEPAD_TAP_SLOP: how far a touch goes before it's a drag and not a tap, on either axis. A
    // stylus tap that wanders into drags wants 20, Chromium's stylus value.
    int slop { kTapSlop };
    // Set by the app, not env.txt: the move that takes a drag past the slop scrolls what it went
    // past the slop by, so a first move that arrives in one lump isn't dropped. Off keeps the
    // slop and that whole move unscrolled.
    bool keepFirstMove { false };
    double longPressMs { kLongPressMs };
    double doubleTapMs { kDoubleTapMs };
    int doubleTapPx { kDoubleTapPx };

    static GestureSettings fromEnvironment()
    {
        GestureSettings settings;
        settings.dragScroll = on(getenv("GAMEPAD_DRAG_SCROLL"));
        settings.axisLock = on(getenv("GAMEPAD_AXIS_LOCK"));
        settings.indicators = on(getenv("GAMEPAD_SCROLL_INDICATORS"));
        settings.wheelAtTouch = on(getenv("GAMEPAD_WHEEL_AT_TOUCH"));
        settings.slop = integerFrom(getenv("GAMEPAD_TAP_SLOP"), 1, 60, settings.slop);
        const char* busy = getenv("GAMEPAD_BUSY_LOOP_MS");
        if (busy && *busy) {
            char* end = nullptr;
            double ms = strtod(busy, &end);
            if (end != busy && !*end && ms >= 0 && ms <= 33)
                settings.busyLoopMs = ms;
        }
        return settings;
    }

    static bool on(const char* value) { return !value || strcmp(value, "0"); }

    // A whole number from a switch's text, kept to lo..hi. Anything else gives the fallback.
    static int integerFrom(const char* text, int lo, int hi, int fallback)
    {
        if (!text || !*text)
            return fallback;
        char* end = nullptr;
        long value = strtol(text, &end, 10);
        return !*end && value >= lo && value <= hi ? static_cast<int>(value) : fallback;
    }

    // One line of what's on, for the log.
    void describe(char* out, size_t size) const
    {
        snprintf(out, size, "drag scrolls %s, axis lock %s, indicators %s, wheel at the finger %s, loop %d ms while touched, slop %d px, "
            "long press %.0f ms, double tap %.0f ms %d px",
            dragScroll ? "on" : "off, GAMEPAD_DRAG_SCROLL=0", axisLock ? "on" : "off", indicators ? "on" : "off", wheelAtTouch ? "on" : "off",
            loopFloorMs(true), slop, longPressMs, doubleTapMs, doubleTapPx);
        size_t used = strlen(out);
        if (keepFirstMove && used < size)
            snprintf(out + used, size - used, ", first move past the slop scrolls");
    }

    // How long a loop pass takes at least, in ms, with a gesture running or not.
    int loopFloorMs(bool gesture) const { return gesture && busyLoopMs > 0 ? static_cast<int>(std::lround(busyLoopMs)) : 33; }
};

// A touch held still long enough to be a long press: within the slop of where it went down, on
// either axis, for the hold time. One that goes past the slop never fires, and one that fired
// lifts as nothing, not a tap.
class LongPress {
public:
    static constexpr double kHoldMs = kLongPressMs;
    static constexpr int kSlop = kTapSlop;

    explicit LongPress(double holdMs = kHoldMs, int slop = kSlop)
        : m_holdMs(holdMs)
        , m_slop(slop)
    {
    }

    void down(int x, int y, double now)
    {
        m_down = true;
        m_broken = false;
        m_fired = false;
        m_x = x;
        m_y = y;
        m_at = now;
    }

    void move(int x, int y)
    {
        if (m_down && (std::abs(x - m_x) > m_slop || std::abs(y - m_y) > m_slop))
            m_broken = true;
    }

    void up() { m_down = false; }

    // True once a touch, on the first call at or past the hold time with it still down and within
    // the slop.
    bool fire(double now)
    {
        if (!m_down || m_broken || m_fired || now - m_at < m_holdMs)
            return false;
        m_fired = true;
        return true;
    }

    // Whether the touch down now, or the last one, became a long press.
    bool fired() const { return m_fired; }
    int x() const { return m_x; }
    int y() const { return m_y; }
    double holdMs() const { return m_holdMs; }

private:
    double m_holdMs;
    int m_slop;
    bool m_down { false };
    bool m_broken { false };
    bool m_fired { false };
    int m_x { 0 };
    int m_y { 0 };
    double m_at { 0 };
};

// When two taps make a double tap: the gap from one lift to the next touch, and how far apart on
// either axis.
class DoubleTap {
public:
    static constexpr double kIntervalMs = kDoubleTapMs;
    static constexpr int kDistance = kDoubleTapPx;

    // A tap at x, y on page, a tab's id, that went down at downAt and lifted at upAt. True when it's
    // the second of a double tap, which uses both up, so a third tap starts over.
    bool tap(int x, int y, int page, double downAt, double upAt)
    {
        bool second = m_have && page == m_page && downAt - m_at <= kIntervalMs && std::abs(x - m_x) <= kDistance && std::abs(y - m_y) <= kDistance;
        m_have = !second;
        m_x = x;
        m_y = y;
        m_page = page;
        m_at = upAt;
        return second;
    }

    // Anything but a tap in between, like a drag or a button, keeps the next tap from pairing.
    void reset() { m_have = false; }

private:
    bool m_have { false };
    int m_x { 0 };
    int m_y { 0 };
    int m_page { -1 };
    double m_at { 0 };
};

// A drag that starts along an axis stays on it: the other axis's moves drop until the finger has
// gone twice the slop off it, and then the drag is free for good. It starts along an axis when the
// first move past the slop went more than ratio times as far along that axis as across it, and
// under the slop across.

class AxisLock {
public:
    enum class Axis {
        None,
        X,
        Y,
    };

    // The drag starts with the finger dx, dy from where it went down.
    void start(double dx, double dy, bool on, double ratio, int slop)
    {
        m_axis = Axis::None;
        m_off = 0;
        m_limit = 2.0 * slop;
        if (!on || (!dx && !dy))
            return;
        double along = std::max(std::fabs(dx), std::fabs(dy));
        double across = std::min(std::fabs(dx), std::fabs(dy));
        if (across >= slop || along <= ratio * across)
            return;
        m_axis = std::fabs(dx) > std::fabs(dy) ? Axis::X : Axis::Y;
    }

    // A move of dx, dy, with the locked-out axis taken away while the lock holds.
    void filter(double& dx, double& dy)
    {
        if (m_axis == Axis::None)
            return;
        double& off = m_axis == Axis::X ? dy : dx;
        m_off += off;
        if (std::fabs(m_off) > m_limit) {
            // Free from here, and the move that broke it goes through whole.
            m_axis = Axis::None;
            return;
        }
        off = 0;
    }

    Axis axis() const { return m_axis; }

private:
    Axis m_axis { Axis::None };
    double m_off { 0 };
    double m_limit { 0 };
};

// A page let go of mid-drag keeps going, slowing by kGlideSlowing a 60 Hz frame until it's under
// kGlideStop GamePad pixels a frame. Speeds are the scroll's, positive down and right.
class Glide {
public:
    // Starts at x, y pixels a frame at now, or doesn't when that's under the stop.
    bool start(double x, double y, double now)
    {
        m_x = x;
        m_y = y;
        m_at = now;
        m_carry = 0;
        if (std::hypot(m_x, m_y) < kGlideStop)
            m_x = m_y = 0;
        return running();
    }

    // The scroll for every whole frame up to now, added to x, y. False once it stopped.
    bool step(double now, double& x, double& y)
    {
        if (!running())
            return false;
        // A gap of a second or more, a dialog say, picks up from one frame.
        double frames = now - m_at < 1000 ? (now - m_at) * kGestureFramesPerMs + m_carry : 1;
        m_at = now;
        while (frames >= 1 && running()) {
            frames -= 1;
            x += m_x;
            y += m_y;
            m_x *= kGlideSlowing;
            m_y *= kGlideSlowing;
            if (std::hypot(m_x, m_y) < kGlideStop)
                m_x = m_y = 0;
        }
        m_carry = running() ? frames : 0;
        return running();
    }

    // An end of the page took the scroll on one axis or both.
    void stopAxis(bool x, bool y)
    {
        if (x)
            m_x = 0;
        if (y)
            m_y = 0;
    }

    void stop() { m_x = m_y = 0; }
    bool running() const { return m_x || m_y; }
    double x() const { return m_x; }
    double y() const { return m_y; }

    // How far a glide from speed px a frame goes before it stops, and in how many frames.
    static double distance(double speed, int* frames = nullptr)
    {
        double total = 0;
        int count = 0;
        while (speed >= kGlideStop) {
            total += speed;
            speed *= kGlideSlowing;
            ++count;
        }
        if (frames)
            *frames = count;
        return total;
    }

private:
    double m_x { 0 };
    double m_y { 0 };
    double m_at { 0 };
    double m_carry { 0 };
};

// How the scroll indicators fade, frame by frame at 60 a second: In over inFrames when something
// scrolls, held while it goes on and for hold milliseconds after, then Out over outFrames. Coming
// back while fading out starts In from the frame that matches how far Out had got.
class IndicatorFade {
public:
    enum class Phase {
        Hidden,
        In,
        Shown,
        Out,
    };

    // The console browser's ScrollIndicatorDrc: In and Out are 10 frames. The wait isn't in the
    // layout, and 1000 ms is a pick.
    static constexpr float kFrames = 10;
    static constexpr double kHoldMs = 1000;

    IndicatorFade(float inFrames = kFrames, float outFrames = kFrames, double hold = kHoldMs)
        : m_inFrames(inFrames)
        , m_outFrames(outFrames)
        , m_hold(hold)
    {
    }

    // Something scrolled, or a touch went near the edge, at now in milliseconds.
    void wake(double now)
    {
        m_lastWake = now;
        switch (m_phase) {
        case Phase::Hidden:
            m_phase = Phase::In;
            m_since = now;
            break;
        case Phase::Out: {
            // As far into In as Out had left showing.
            float shown = 1 - std::min(1.0f, frame(now) / m_outFrames);
            m_phase = Phase::In;
            m_since = now - shown * m_inFrames / kFramesPerMs;
            break;
        }
        case Phase::In:
        case Phase::Shown:
            break;
        }
    }

    // Moves the phase on to now.
    void step(double now)
    {
        if (m_phase == Phase::In && frame(now) >= m_inFrames) {
            m_phase = Phase::Shown;
            m_since = m_since + m_inFrames / kFramesPerMs;
        }
        if (m_phase == Phase::Shown && now - m_lastWake >= m_hold) {
            m_phase = Phase::Out;
            m_since = std::max(m_since, m_lastWake + m_hold);
        }
        if (m_phase == Phase::Out && frame(now) >= m_outFrames)
            m_phase = Phase::Hidden;
    }

    Phase phase() const { return m_phase; }
    // How many frames into its animation the phase is at now, for In and Out.
    float frame(double now) const { return static_cast<float>((now - m_since) * kFramesPerMs); }
    bool visible() const { return m_phase != Phase::Hidden; }
    // Whether the next step changes the look by itself.
    bool moving() const { return m_phase == Phase::In || m_phase == Phase::Out; }

    static constexpr double kFramesPerMs = kGestureFramesPerMs;

private:
    float m_inFrames;
    float m_outFrames;
    double m_hold;
    Phase m_phase { Phase::Hidden };
    double m_since { 0 };
    double m_lastWake { 0 };
};

// A native button's press look, the stock browser's layouts' timings: Select over 2 frames as the
// finger lands on it, Unselect over 4 as it slides off, Decide over 8 as it lifts on it. A button
// draws its pressed look by amount(), 0 at rest and 1 fully pressed, and Decide by decided().
class PressMotion {
public:
    static constexpr float kSelectFrames = 2;
    static constexpr float kUnselectFrames = 4;
    static constexpr float kDecideFrames = 8;

    enum class Phase {
        Rest,
        Select,
        Unselect,
        Decide,
    };

    // The finger landed on the button.
    void select(double now) { begin(Phase::Select, now); }
    // It slid off, or the touch went elsewhere. Starts from the look it had.
    void unselect(double now)
    {
        if (m_phase == Phase::Select)
            begin(Phase::Unselect, now);
    }
    // It lifted on the button, which is used.
    void decide(double now)
    {
        if (m_phase == Phase::Select)
            begin(Phase::Decide, now);
    }

    Phase phase(double now)
    {
        if ((m_phase == Phase::Unselect && frame(now) >= kUnselectFrames) || (m_phase == Phase::Decide && frame(now) >= kDecideFrames))
            m_phase = Phase::Rest;
        return m_phase;
    }

    // How pressed the button looks at now, 0 to 1.
    float amount(double now)
    {
        switch (phase(now)) {
        case Phase::Select:
            return std::min(1.0f, frame(now) / kSelectFrames);
        case Phase::Unselect:
            return m_from * std::max(0.0f, 1 - frame(now) / kUnselectFrames);
        case Phase::Decide:
            return 1;
        case Phase::Rest:
            break;
        }
        return 0;
    }

    // How far through Decide at now, 0 to 1, and 0 outside it.
    float decided(double now) { return phase(now) == Phase::Decide ? std::min(1.0f, frame(now) / kDecideFrames) : 0; }

    // Whether the look still changes by itself, so the app draws again next frame.
    bool moving(double now)
    {
        auto at = phase(now);
        return at == Phase::Unselect || at == Phase::Decide || (at == Phase::Select && frame(now) < kSelectFrames);
    }

private:
    void begin(Phase phase, double now)
    {
        m_from = m_phase == Phase::Select ? std::min(1.0f, frame(now) / kSelectFrames) : 1;
        m_phase = phase;
        m_since = now;
    }
    float frame(double now) const { return static_cast<float>((now - m_since) * kGestureFramesPerMs); }

    Phase m_phase { Phase::Rest };
    double m_since { 0 };
    float m_from { 1 };
};

// What the layer makes of the touches, for the app to hand the page.
struct PageGesture {
    enum class Kind {
        // A raw touch: the page gets it as the mouse, as it came.
        PointerDown,
        PointerMove,
        PointerUp,
        // A tap, at the point it went down, on the lift. The page gets a press and a release
        // there and no move. second is the second of a double tap, and held a long press.
        Tap,
        // Held still past the hold time, at the point it went down. The finger is still down.
        LongPress,
        // Scroll the view by dx, dy GamePad pixels, positive down and right, with the finger (or
        // the lift point for a glide) at x, y.
        Scroll,
    };
    enum class Phase {
        Began,
        Changed,
        Ended,
        Momentum,
        MomentumEnded,
    };
    Kind kind { Kind::Tap };
    Phase phase { Phase::Changed };
    double x { 0 };
    double y { 0 };
    double dx { 0 };
    double dy { 0 };
    // When the sample behind it was taken, in ms on the caller's clock.
    double time { 0 };
    bool second { false };
    bool held { false };
};

// The gestures of one screen that is a page.
class GestureLayer {
public:
    explicit GestureLayer(const GestureSettings& settings = { })
        : m_settings(settings)
        , m_longPress(settings.longPressMs, settings.slop)
    {
    }

    const GestureSettings& settings() const { return m_settings; }

    // The finger went down at x, y at now. raw makes this touch the page's mouse throughout.
    void down(double x, double y, double now, bool raw, std::vector<PageGesture>& out)
    {
        stopGlide(now, out);
        m_state = raw || !m_settings.dragScroll ? State::Raw : State::Pressed;
        m_startX = m_x = x;
        m_startY = m_y = y;
        m_downAt = now;
        if (m_state == State::Raw) {
            out.push_back(pointer(PageGesture::Kind::PointerDown, x, y, now));
            return;
        }
        m_longPress.down(static_cast<int>(x), static_cast<int>(y), now);
    }

    void move(double x, double y, double now, std::vector<PageGesture>& out)
    {
        switch (m_state) {
        case State::Idle:
            return;
        case State::Raw:
            if (x == m_x && y == m_y)
                return;
            m_x = x;
            m_y = y;
            out.push_back(pointer(PageGesture::Kind::PointerMove, x, y, now));
            return;
        case State::Pressed:
            m_longPress.move(static_cast<int>(x), static_cast<int>(y));
            if (m_longPress.fired() || std::max(std::fabs(x - m_startX), std::fabs(y - m_startY)) <= m_settings.slop)
                return;
            // Past the slop it's a drag from here. The way it came isn't scrolled, or with
            // keepFirstMove only the slop isn't.
            m_state = State::Dragging;
            m_began = false;
            m_doubleTap.reset();
            m_axis.start(x - m_startX, y - m_startY, m_settings.axisLock, m_settings.axisLockRatio, m_settings.slop);
            m_x = x;
            m_y = y;
            if (m_settings.keepFirstMove) {
                double slop = m_settings.slop;
                double dx = x - m_startX - std::clamp(x - m_startX, -slop, slop);
                double dy = y - m_startY - std::clamp(y - m_startY, -slop, slop);
                m_axis.filter(dx, dy);
                if (dx || dy) {
                    out.push_back(scroll(PageGesture::Phase::Began, -dx, -dy, now));
                    m_began = true;
                }
            }
            return;
        case State::Dragging: {
            double dx = x - m_x;
            double dy = y - m_y;
            m_x = x;
            m_y = y;
            m_axis.filter(dx, dy);
            if (!dx && !dy)
                return;
            out.push_back(scroll(m_began ? PageGesture::Phase::Changed : PageGesture::Phase::Began, -dx, -dy, now));
            m_began = true;
            return;
        }
        }
    }

    // The finger lifted at now, going speedX, speedY GamePad pixels a frame.
    void up(double now, double speedX, double speedY, std::vector<PageGesture>& out)
    {
        auto state = std::exchange(m_state, State::Idle);
        m_longPress.up();
        switch (state) {
        case State::Idle:
            return;
        case State::Raw:
            out.push_back(pointer(PageGesture::Kind::PointerUp, m_x, m_y, now));
            return;
        case State::Pressed: {
            PageGesture tap = pointer(PageGesture::Kind::Tap, m_startX, m_startY, now);
            tap.held = m_longPress.fired();
            if (tap.held)
                m_doubleTap.reset();
            else
                tap.second = m_doubleTap.tap(static_cast<int>(m_startX), static_cast<int>(m_startY), 0, m_downAt, now);
            out.push_back(tap);
            return;
        }
        case State::Dragging: {
            double vx = -speedX;
            double vy = -speedY;
            m_axis.filter(vx, vy);
            if (m_began)
                out.push_back(scroll(PageGesture::Phase::Ended, 0, 0, now));
            m_glide.start(vx, vy, now);
            return;
        }
        }
    }

    // The touch was taken away (the keyboard, another screen): no tap and no glide.
    void cancel(double now, std::vector<PageGesture>& out)
    {
        auto state = std::exchange(m_state, State::Idle);
        m_longPress.up();
        if (state == State::Raw)
            out.push_back(pointer(PageGesture::Kind::PointerUp, m_x, m_y, now));
        else if (state == State::Dragging && m_began)
            out.push_back(scroll(PageGesture::Phase::Ended, 0, 0, now));
        stopGlide(now, out);
    }

    // Once a loop pass: a hold that became a long press, and the glide up to now.
    void step(double now, std::vector<PageGesture>& out)
    {
        if (m_state == State::Pressed && m_longPress.fire(now))
            out.push_back(pointer(PageGesture::Kind::LongPress, m_startX, m_startY, now));
        if (!m_glide.running())
            return;
        double dx = 0;
        double dy = 0;
        bool going = m_glide.step(now, dx, dy);
        if (dx || dy)
            out.push_back(scroll(PageGesture::Phase::Momentum, dx, dy, now));
        if (!going)
            out.push_back(scroll(PageGesture::Phase::MomentumEnded, 0, 0, now));
    }

    // The page couldn't move the way the last scroll asked, on one axis or both: a glide stops
    // there.
    void blocked(bool x, bool y, double now, std::vector<PageGesture>& out)
    {
        if (!m_glide.running())
            return;
        m_glide.stopAxis(x, y);
        if (!m_glide.running())
            out.push_back(scroll(PageGesture::Phase::MomentumEnded, 0, 0, now));
    }

    // Whether a finger is down or a glide runs, for the loop's pace.
    bool active() const { return m_state != State::Idle || m_glide.running(); }
    bool touching() const { return m_state != State::Idle; }
    bool dragging() const { return m_state == State::Dragging; }
    bool raw() const { return m_state == State::Raw; }
    bool gliding() const { return m_glide.running(); }
    AxisLock::Axis lockedAxis() const { return m_axis.axis(); }

private:
    enum class State {
        Idle,
        Raw,
        Pressed,
        Dragging,
    };

    void stopGlide(double now, std::vector<PageGesture>& out)
    {
        if (!m_glide.running())
            return;
        m_glide.stop();
        out.push_back(scroll(PageGesture::Phase::MomentumEnded, 0, 0, now));
    }

    static PageGesture pointer(PageGesture::Kind kind, double x, double y, double now)
    {
        PageGesture gesture;
        gesture.kind = kind;
        gesture.x = x;
        gesture.y = y;
        gesture.time = now;
        return gesture;
    }

    PageGesture scroll(PageGesture::Phase phase, double dx, double dy, double now) const
    {
        PageGesture gesture = pointer(PageGesture::Kind::Scroll, m_x, m_y, now);
        gesture.phase = phase;
        gesture.dx = dx;
        gesture.dy = dy;
        return gesture;
    }

    GestureSettings m_settings;
    State m_state { State::Idle };
    LongPress m_longPress;
    DoubleTap m_doubleTap;
    AxisLock m_axis;
    Glide m_glide;
    bool m_began { false };
    double m_startX { 0 };
    double m_startY { 0 };
    double m_x { 0 };
    double m_y { 0 };
    double m_downAt { 0 };
};

} // namespace Present
