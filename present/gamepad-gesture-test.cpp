// The gesture layer on the Mac: taps at several lengths, the slop, double taps, long presses, drags
// with axis lock, glides and their ends, the raw mouse opt-out and the switches, first on clean
// paths and then on the gesture battery's finger paths with panel noise, read the way the tight
// reader reads them, and PageGestures on a stand-in View. make gamepad-gesture-test runs it and
// prints the battery table.

#include "GamePadGestures.h"
#include "PageGestures.h"
#include "TouchTraces.h"

#include <cstdio>
#include <cstdlib>

using namespace Present;

static int failures = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);   \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

namespace {

using Kind = PageGesture::Kind;
using Phase = PageGesture::Phase;

// A page that scrolls from 0 to range on y, and what the layer did to it.
struct Outcome {
    std::vector<PageGesture> gestures;
    int taps { 0 };
    int seconds { 0 };
    int held { 0 };
    int longPresses { 0 };
    double longPressAt { -1 };
    int pointers { 0 };
    double dragX { 0 };
    double dragY { 0 };
    // The finger's travel from the touch-down when the first scroll went out.
    double firstScrollAt { -1 };
    double firstScrollTravel { -1 };
    double coast { 0 };
    double coastMs { 0 };
    double lastGlideAt { -1 };
    double liftAt { -1 };
    double position { 0 };
    bool blocked { false };
};

struct Page {
    double range { 1e9 };
    double position { 5e8 };
};

// The layer's output for one gesture, onto outcome, scrolling page.
void take(GestureLayer& layer, std::vector<PageGesture>& out, Outcome& outcome, Page& page, double startX, double startY, double x, double y)
{
    for (auto& gesture : out) {
        outcome.gestures.push_back(gesture);
        switch (gesture.kind) {
        case Kind::Tap:
            ++outcome.taps;
            outcome.seconds += gesture.second;
            outcome.held += gesture.held;
            break;
        case Kind::LongPress:
            ++outcome.longPresses;
            outcome.longPressAt = gesture.time;
            break;
        case Kind::PointerDown:
        case Kind::PointerMove:
        case Kind::PointerUp:
            ++outcome.pointers;
            break;
        case Kind::Scroll: {
            if (!gesture.dx && !gesture.dy)
                break;
            double before = page.position;
            page.position = std::clamp(page.position + gesture.dy, 0.0, page.range);
            bool stuck = page.position == before;
            if (gesture.phase == Phase::Momentum) {
                outcome.coast += gesture.dy;
                outcome.lastGlideAt = gesture.time;
            } else {
                outcome.dragX += gesture.dx;
                outcome.dragY += gesture.dy;
                if (outcome.firstScrollAt < 0) {
                    outcome.firstScrollAt = gesture.time;
                    outcome.firstScrollTravel = std::max(std::fabs(x - startX), std::fabs(y - startY));
                }
            }
            if (stuck) {
                outcome.blocked = true;
                std::vector<PageGesture> more;
                layer.blocked(false, true, gesture.time, more);
                outcome.gestures.insert(outcome.gestures.end(), more.begin(), more.end());
            }
            break;
        }
        }
    }
    out.clear();
    outcome.position = page.position;
}

// A clean path: a sample every 5.56 ms straight from the path, the loop every loopMs, the lift at
// the path's lift speed.
Outcome runClean(const std::vector<PathPoint>& path, const GestureSettings& settings = { }, Page page = { }, bool raw = false,
    double loopMs = 16, double tail = 3000)
{
    GestureLayer layer(settings);
    return [&] {
        Outcome outcome;
        std::vector<PageGesture> out;
        double step = 1000 / 180.0;
        double ms = path.front().ms;
        double nextLoop = ms;
        double startX = path.front().x;
        double startY = path.front().y;
        layer.down(startX, startY, ms, raw, out);
        take(layer, out, outcome, page, startX, startY, startX, startY);
        double x = startX;
        double y = startY;
        for (ms += step; ms <= path.back().ms; ms += step) {
            auto at = pathAt(path, ms);
            x = at.x;
            y = at.y;
            layer.move(x, y, ms, out);
            if (ms >= nextLoop) {
                layer.step(ms, out);
                nextLoop += loopMs;
            }
            take(layer, out, outcome, page, startX, startY, x, y);
        }
        auto speed = pathLiftSpeed(path);
        double lift = path.back().ms;
        outcome.liftAt = lift;
        layer.up(lift, speed.x, speed.y, out);
        take(layer, out, outcome, page, startX, startY, x, y);
        for (double now = lift; now <= lift + tail; now += loopMs) {
            layer.step(now, out);
            take(layer, out, outcome, page, startX, startY, x, y);
        }
        if (outcome.lastGlideAt >= 0)
            outcome.coastMs = outcome.lastGlideAt - lift;
        return outcome;
    }();
}

// The battery's path with 4 px of panel noise, read every 8 ms by the tight reader into the queue
// the apps take from, then the layer on a loopMs loop that drains it, the way an engine loop does.
Outcome runTrace(const std::vector<PathPoint>& path, uint32_t seed, double loopMs = 16, const GestureSettings& settings = { })
{
    TraceOptions trace;
    trace.seed = seed;
    trace.phaseMs = (seed % 7) * 0.7;
    auto samples = sampleGesture(path, trace);
    GamePadFeed feed;
    feed.ticksPerMs = kReplayTicksPerMs;
    feed.spacing = static_cast<int64_t>(std::lround(1000.0 / 180 * kReplayTicksPerMs));
    GamePadCounts counts;
    std::vector<GamePadEvent> queue;
    GestureLayer layer(settings);
    Outcome outcome;
    Page page;
    std::vector<PageGesture> out;
    size_t next = 0;
    double startX = 0;
    double startY = 0;
    double x = 0;
    double y = 0;
    double readAt = samples.front().ms + 4;
    double end = path.back().ms + 3000;
    for (double now = path.front().ms; now <= end; now += loopMs) {
        for (; readAt <= now; readAt += 8) {
            std::vector<GamePadSample> read;
            while (next < samples.size() && samples[next].ms <= readAt) {
                auto& sample = samples[next++];
                GamePadSample one;
                one.touched = sample.touched;
                one.x = sample.x;
                one.y = sample.y;
                one.validity = sample.validity;
                read.insert(read.begin(), one);
            }
            if (!read.empty())
                feedNewestFirst(feed, read.data(), static_cast<int>(read.size()), static_cast<int64_t>(std::lround(readAt * kReplayTicksPerMs)), queue, counts);
        }
        for (auto& event : queue) {
            double ms = event.time / kReplayTicksPerMs;
            if (event.kind == GamePadEvent::Kind::TouchDown) {
                startX = x = event.x;
                startY = y = event.y;
                layer.down(x, y, ms, false, out);
            } else if (event.kind == GamePadEvent::Kind::TouchMove) {
                x = event.x;
                y = event.y;
                layer.move(x, y, ms, out);
            } else if (event.kind == GamePadEvent::Kind::TouchUp) {
                outcome.liftAt = ms;
                layer.up(ms, event.speedX, event.speedY, out);
            }
            take(layer, out, outcome, page, startX, startY, x, y);
        }
        queue.clear();
        layer.step(now, out);
        take(layer, out, outcome, page, startX, startY, x, y);
    }
    if (outcome.lastGlideAt >= 0)
        outcome.coastMs = outcome.lastGlideAt - outcome.liftAt;
    return outcome;
}

std::vector<PathPoint> still(double ms, double x = 300, double y = 200)
{
    return { { 0, x, y }, { ms, x, y } };
}

void taps()
{
    for (double ms : { 30.0, 80.0, 150.0, 300.0, 500.0 }) {
        auto outcome = runClean(still(ms));
        CHECK(outcome.taps == 1);
        CHECK(outcome.held == 0);
        CHECK(outcome.longPresses == 0);
        CHECK(outcome.dragY == 0 && outcome.coast == 0);
        CHECK(outcome.pointers == 0);
        // The tap goes out at the point the touch went down.
        CHECK(outcome.gestures.back().x == 300 && outcome.gestures.back().y == 200);
    }
    auto held = runClean(still(800));
    CHECK(held.longPresses == 1);
    CHECK(held.longPressAt >= 525 && held.longPressAt < 525 + 16);
    CHECK(held.taps == 1 && held.held == 1);

    // 12 px of wobble is still a tap, 14 is a drag that scrolls nothing it came through.
    auto wobble = runClean({ { 0, 300, 200 }, { 100, 300, 212 }, { 200, 300, 200 } });
    CHECK(wobble.taps == 1 && wobble.dragY == 0);
    auto past = runClean({ { 0, 300, 200 }, { 100, 300, 214 } });
    CHECK(past.taps == 0);
    CHECK(past.firstScrollAt < 0 || past.dragY == 0);
    // With the slop at 20, 14 is a tap and 22 is a drag.
    GestureSettings wide;
    wide.slop = 20;
    auto widePast = runClean({ { 0, 300, 200 }, { 100, 300, 214 } }, wide);
    CHECK(widePast.taps == 1 && widePast.dragY == 0);
    auto wideDrag = runClean({ { 0, 300, 200 }, { 100, 300, 222 } }, wide);
    CHECK(wideDrag.taps == 0);
    auto drag = runClean({ { 0, 300, 300 }, { 1000, 300, 200 } });
    CHECK(drag.taps == 0);
    // Content follows the finger: the finger went up 100, the view goes down by what's past the slop.
    CHECK(drag.dragY > 84 && drag.dragY < 87);
    CHECK(drag.firstScrollTravel > 13 && drag.firstScrollTravel < 15.5);
    // A slow drag lifts under the glide's stop and doesn't glide.
    CHECK(drag.coast == 0);
    // A long press held past its time then moved stays a long press, never a drag.
    auto holdThenMove = runClean({ { 0, 300, 300 }, { 700, 300, 300 }, { 900, 300, 200 } });
    CHECK(holdThenMove.longPresses == 1 && holdThenMove.dragY == 0 && holdThenMove.held == 1);
    // Moving off before the hold time: no long press.
    auto moved = runClean({ { 0, 300, 300 }, { 300, 300, 260 }, { 900, 300, 260 } });
    CHECK(moved.longPresses == 0 && moved.taps == 0);
}

void doubleTaps()
{
    auto twoTaps = [](double gap, double apart) {
        GestureLayer layer;
        std::vector<PageGesture> out;
        layer.down(300, 200, 0, false, out);
        layer.up(60, 0, 0, out);
        layer.down(300 + apart, 200, 60 + gap, false, out);
        layer.up(120 + gap, 0, 0, out);
        return out.size() == 2 && out[0].kind == Kind::Tap && out[1].kind == Kind::Tap && !out[0].second && out[1].second;
    };
    CHECK(twoTaps(200, 20));
    CHECK(twoTaps(250, 30));
    CHECK(!twoTaps(300, 0));
    CHECK(!twoTaps(100, 40));

    // A third tap starts over, and a drag between keeps two taps from pairing.
    GestureLayer layer;
    std::vector<PageGesture> out;
    for (int i = 0; i < 3; ++i) {
        layer.down(300, 200, i * 200, false, out);
        layer.up(i * 200 + 50, 0, 0, out);
    }
    CHECK(out.size() == 3 && !out[0].second && out[1].second && !out[2].second);
    out.clear();
    layer.down(300, 200, 2000, false, out);
    layer.up(2050, 0, 0, out);
    layer.down(300, 200, 2100, false, out);
    layer.move(300, 260, 2150, out);
    layer.up(2200, 0, 0, out);
    layer.down(300, 200, 2300, false, out);
    layer.up(2350, 0, 0, out);
    CHECK(out.back().kind == Kind::Tap && !out.back().second);
}

void glides()
{
    // Let go at 10 px a frame up the page: the glide is 0.94 a frame down to 3.
    auto flick = runClean({ { 0, 300, 400 }, { 500, 300, 100 } });
    int frames = 0;
    double expected = Glide::distance(10, &frames);
    CHECK(expected > 110 && expected < 125);
    CHECK(std::fabs(flick.coast - expected) < 0.5);
    CHECK(std::fabs(flick.coastMs - frames * 1000 / 60.0) < 40);
    CHECK(flick.gestures.back().phase == Phase::MomentumEnded);

    // The same lift, then held still before lifting: no glide.
    auto held = runClean({ { 0, 300, 400 }, { 500, 300, 100 }, { 900, 300, 100 } });
    CHECK(held.coast == 0);

    // A glide at a slower loop goes as far, in the same time.
    auto slow = runClean({ { 0, 300, 400 }, { 500, 300, 100 } }, { }, { }, false, 33);
    CHECK(std::fabs(slow.coast - expected) < 11);

    // Into the end of the page: the glide stops there and the page doesn't go past it.
    Page page;
    page.range = 1000;
    page.position = 950;
    auto end = runClean({ { 0, 300, 400 }, { 500, 300, 100 } }, { }, page);
    CHECK(end.blocked);
    CHECK(end.position == 1000);
    CHECK(end.gestures.back().phase == Phase::MomentumEnded);

    // Dragged past the top: nothing moves and nothing comes back.
    page.position = 0;
    auto top = runClean({ { 0, 300, 100 }, { 500, 300, 400 } }, { }, page);
    CHECK(top.position == 0);

    // A new touch stops a glide.
    GestureLayer layer;
    std::vector<PageGesture> out;
    layer.down(300, 400, 0, false, out);
    layer.move(300, 300, 50, out);
    layer.up(60, 0, -20, out);
    CHECK(layer.gliding() && layer.active());
    layer.step(100, out);
    out.clear();
    layer.down(300, 300, 120, false, out);
    CHECK(!layer.gliding());
    CHECK(out.size() == 1 && out[0].phase == Phase::MomentumEnded);
}

void axisLock()
{
    // 10 degrees off up and down: locked to y, x drops while it's within 26 px of the line.
    auto locked = runClean({ { 0, 300, 400 }, { 1000, 300 + 120 * std::tan(10 * 3.14159265 / 180), 280 } });
    CHECK(locked.dragX == 0);
    CHECK(locked.dragY > 100);
    // Further along the same line it's past 26 px off and free.
    auto drifted = runClean({ { 0, 300, 400 }, { 1000, 300 + 300 * std::tan(10 * 3.14159265 / 180), 100 } });
    CHECK(drifted.dragX < -10);
    // Then 2x the slop sideways frees it.
    auto freed = runClean({ { 0, 300, 400 }, { 500, 300, 200 }, { 900, 360, 200 } });
    CHECK(freed.dragX < -25);
    // Chromium's ratio: 35 degrees off an axis (1.43) locks, 40 degrees (1.19) doesn't, and a first
    // move with the slop or more across doesn't however long it is.
    AxisLock lock;
    lock.start(-10, -14, true, 1.25, 13);
    CHECK(lock.axis() == AxisLock::Axis::Y);
    lock.start(15, 3, true, 1.25, 13);
    CHECK(lock.axis() == AxisLock::Axis::X);
    lock.start(-12, -14, true, 1.25, 13);
    CHECK(lock.axis() == AxisLock::Axis::None);
    lock.start(14, 40, true, 1.25, 13);
    CHECK(lock.axis() == AxisLock::Axis::None);
    lock.start(0, 14, false, 1.25, 13);
    CHECK(lock.axis() == AxisLock::Axis::None);
    // 45 degrees: free from the start.
    auto diagonal = runClean({ { 0, 200, 400 }, { 1000, 400, 200 } });
    CHECK(diagonal.dragX < -150 && diagonal.dragY > 150);
    // Off: the small sideways part goes through.
    GestureSettings off;
    off.axisLock = false;
    auto unlocked = runClean({ { 0, 300, 400 }, { 1000, 350, 100 } }, off);
    CHECK(unlocked.dragX < -40);
    // A glide keeps the lock.
    auto flick = runClean({ { 0, 300, 400 }, { 500, 320, 100 } });
    CHECK(flick.coast > 100);
    for (auto& gesture : flick.gestures)
        CHECK(gesture.kind != Kind::Scroll || gesture.dx == 0);
}

void rawMouse()
{
    auto raw = runClean({ { 0, 300, 400 }, { 500, 300, 100 } }, { }, { }, true);
    CHECK(raw.taps == 0 && raw.dragY == 0 && raw.coast == 0);
    CHECK(raw.gestures.front().kind == Kind::PointerDown && raw.gestures.back().kind == Kind::PointerUp);
    CHECK(raw.pointers > 50);
    GestureSettings off;
    off.dragScroll = false;
    auto all = runClean(still(800), off);
    CHECK(all.longPresses == 0 && all.taps == 0 && all.pointers == 2);
}

void scrollPhases()
{
    auto flick = runClean({ { 0, 300, 400 }, { 500, 300, 100 } });
    std::vector<Phase> phases;
    for (auto& gesture : flick.gestures) {
        if (gesture.kind == Kind::Scroll && (phases.empty() || phases.back() != gesture.phase))
            phases.push_back(gesture.phase);
    }
    std::vector<Phase> expected { Phase::Began, Phase::Changed, Phase::Ended, Phase::Momentum, Phase::MomentumEnded };
    CHECK(phases == expected);
    // Every scroll carries the finger's point, and the glide the lift's.
    for (auto& gesture : flick.gestures) {
        if (gesture.kind == Kind::Scroll && gesture.phase == Phase::Momentum)
            CHECK(gesture.x == 300 && std::fabs(gesture.y - 100) < 1);
    }
}

void pressMotion()
{
    PressMotion press;
    double frame = 1000 / 60.0;
    press.select(0);
    CHECK(press.amount(frame) > 0.4f && press.amount(frame) < 0.6f);
    CHECK(press.amount(2 * frame) == 1);
    CHECK(press.moving(frame) && !press.moving(3 * frame));
    press.decide(100);
    CHECK(press.phase(100 + 7 * frame) == PressMotion::Phase::Decide);
    CHECK(press.decided(100 + 4 * frame) > 0.45f && press.decided(100 + 4 * frame) < 0.55f);
    CHECK(press.phase(100 + 8 * frame + 1) == PressMotion::Phase::Rest);
    press.select(1000);
    press.unselect(1000 + frame);
    CHECK(press.amount(1000 + frame) > 0.4f && press.amount(1000 + frame) < 0.6f);
    CHECK(press.amount(1000 + 4 * frame) > 0.1f && press.amount(1000 + 4 * frame) < 0.15f);
    CHECK(press.phase(1000 + 5 * frame + 1) == PressMotion::Phase::Rest);
    // Decide without Select does nothing.
    PressMotion idle;
    idle.decide(0);
    CHECK(idle.phase(1) == PressMotion::Phase::Rest);
}

void switches()
{
    unsetenv("GAMEPAD_DRAG_SCROLL");
    unsetenv("GAMEPAD_AXIS_LOCK");
    unsetenv("GAMEPAD_SCROLL_INDICATORS");
    unsetenv("GAMEPAD_WHEEL_AT_TOUCH");
    unsetenv("GAMEPAD_BUSY_LOOP_MS");
    unsetenv("GAMEPAD_TAP_SLOP");
    auto defaults = GestureSettings::fromEnvironment();
    CHECK(defaults.slop == 13);
    setenv("GAMEPAD_TAP_SLOP", "20", 1);
    CHECK(GestureSettings::fromEnvironment().slop == 20);
    for (const char* bad : { "x", "0", "-1", "61", "2.5" }) {
        setenv("GAMEPAD_TAP_SLOP", bad, 1);
        CHECK(GestureSettings::fromEnvironment().slop == 13);
    }
    unsetenv("GAMEPAD_TAP_SLOP");
    CHECK(defaults.dragScroll && defaults.axisLock && defaults.indicators && defaults.wheelAtTouch);
    CHECK(defaults.busyLoopMs == 16 && defaults.loopFloorMs(true) == 16 && defaults.loopFloorMs(false) == 33);
    setenv("GAMEPAD_DRAG_SCROLL", "0", 1);
    setenv("GAMEPAD_AXIS_LOCK", "0", 1);
    setenv("GAMEPAD_SCROLL_INDICATORS", "0", 1);
    setenv("GAMEPAD_WHEEL_AT_TOUCH", "0", 1);
    setenv("GAMEPAD_BUSY_LOOP_MS", "0", 1);
    auto off = GestureSettings::fromEnvironment();
    CHECK(!off.dragScroll && !off.axisLock && !off.indicators && !off.wheelAtTouch);
    CHECK(off.loopFloorMs(true) == 33);
    setenv("GAMEPAD_BUSY_LOOP_MS", "8", 1);
    CHECK(GestureSettings::fromEnvironment().loopFloorMs(true) == 8);
    for (const char* bad : { "x", "40", "-1" }) {
        setenv("GAMEPAD_BUSY_LOOP_MS", bad, 1);
        CHECK(GestureSettings::fromEnvironment().busyLoopMs == 16);
    }
    unsetenv("GAMEPAD_DRAG_SCROLL");
    unsetenv("GAMEPAD_AXIS_LOCK");
    unsetenv("GAMEPAD_SCROLL_INDICATORS");
    unsetenv("GAMEPAD_WHEEL_AT_TOUCH");
    unsetenv("GAMEPAD_BUSY_LOOP_MS");
}

void indicatorFade()
{
    IndicatorFade fade;
    double frame = 1000 / 60.0;
    fade.wake(0);
    CHECK(fade.phase() == IndicatorFade::Phase::In);
    fade.step(10 * frame);
    CHECK(fade.phase() == IndicatorFade::Phase::Shown);
    fade.step(999);
    CHECK(fade.phase() == IndicatorFade::Phase::Shown);
    fade.step(1001);
    CHECK(fade.phase() == IndicatorFade::Phase::Out);
    fade.step(1000 + 10 * frame + 1);
    CHECK(fade.phase() == IndicatorFade::Phase::Hidden);
}

// The battery's paths with noise, five seeds each, in a table beside the stock applet's numbers in
// Cemu. Checks only what has to hold whatever the noise.
void battery()
{
    std::printf("%-18s %6s %8s %9s %9s %8s %s\n", "gesture", "taps", "long", "slop px", "drag px", "coast px", "coast ms");
    for (auto& gesture : batteryGestures()) {
        double coast = 0;
        double coastMs = 0;
        double slop = 0;
        double drag = 0;
        int taps = 0;
        int longPresses = 0;
        int slops = 0;
        constexpr int kSeeds = 5;
        for (uint32_t seed = 1; seed <= kSeeds; ++seed) {
            auto outcome = runTrace(gesture.path, seed);
            coast += std::fabs(outcome.coast) / kSeeds;
            coastMs += outcome.coastMs / kSeeds;
            drag += std::fabs(outcome.dragY) / kSeeds;
            taps += outcome.taps;
            longPresses += outcome.longPresses;
            if (outcome.firstScrollTravel >= 0) {
                slop += outcome.firstScrollTravel;
                ++slops;
            }
            bool tap = gesture.name.rfind("tap-", 0) == 0;
            if (tap || gesture.name == "hold")
                CHECK(outcome.taps == 1 && outcome.dragY == 0 && outcome.coast == 0);
            if (gesture.name == "tap-800" || gesture.name == "hold")
                CHECK(outcome.longPresses == 1 && outcome.held == 1);
            else if (tap)
                CHECK(outcome.longPresses == 0 && outcome.held == 0);
            if (gesture.name.rfind("drag-", 0) == 0 || gesture.name.rfind("flick-", 0) == 0)
                CHECK(outcome.taps == 0 && outcome.dragY != 0);
            if (gesture.name == "drag-hold-release")
                CHECK(outcome.coast == 0);
            if (gesture.name.rfind("flick-", 0) == 0 || gesture.name.find("-600") != std::string::npos || gesture.name.find("-1500") != std::string::npos)
                CHECK(std::fabs(outcome.coast) > 50);
        }
        // A 50 px/s drag is under the 3 px a frame a page glides at, but through 4 px of noise the
        // 30 ms line reads over it now and then, as stock's does.
        if (gesture.name == "drag-up-50" || gesture.name == "drag-down-50")
            CHECK(coast < 20);
        std::printf("%-18s %6d %8d %9.1f %9.1f %8.1f %8.0f\n", gesture.name.c_str(), taps, longPresses, slops ? slop / slops : 0.0, drag, coast,
            coastMs);
    }
}

// The battery's drags with keepFirstMove: the first scroll comes at the slop, and a busy loop's
// first lump is scrolled, not dropped.
void firstMove()
{
    GestureSettings kept;
    kept.keepFirstMove = true;
    std::printf("%-18s %7s %9s %9s %9s\n", "keepFirstMove", "loop ms", "first at", "drag px", "was px");
    for (auto& gesture : batteryGestures()) {
        if (gesture.name.rfind("drag-", 0) || gesture.name == "drag-hold-release")
            continue;
        for (double loopMs : { 16.0, 100.0 }) {
            auto before = runTrace(gesture.path, 1, loopMs);
            auto after = runTrace(gesture.path, 1, loopMs, kept);
            CHECK(after.firstScrollTravel > 13 && after.firstScrollTravel < before.firstScrollTravel + 0.5);
            CHECK(std::fabs(after.dragY) >= std::fabs(before.dragY));
            CHECK(std::fabs(after.dragY) - std::fabs(before.dragY) <= before.firstScrollTravel);
            std::printf("%-18s %7.0f %9.1f %9.1f %9.1f\n", gesture.name.c_str(), loopMs, after.firstScrollTravel, std::fabs(after.dragY),
                std::fabs(before.dragY));
        }
    }
}

// What PageGestures asks of a View.
struct FakeView {
    struct Call {
        char what;
        Biscotti::Pointer pointer;
        int x;
        int y;
        int dx;
        int dy;
        Biscotti::ScrollPhase phase;
        double ageMs;
    };
    std::vector<Call> calls;
    bool raw { false };
    // Scrolls after this many go nowhere, as at the end of a page.
    int room { 1 << 30 };

    bool pointer(Biscotti::Pointer pointer, int x, int y)
    {
        calls.push_back({ 'p', pointer, x, y, 0, 0, Biscotti::ScrollPhase::None, 0 });
        return true;
    }
    bool scroll(int dx, int dy)
    {
        calls.push_back({ 'c', Biscotti::Pointer::Down, 0, 0, dx, dy, Biscotti::ScrollPhase::None, 0 });
        return room-- > 0;
    }
    bool scroll(int dx, int dy, const Biscotti::ScrollAt& at)
    {
        calls.push_back({ 's', Biscotti::Pointer::Down, at.x, at.y, dx, dy, at.phase, at.ageMs });
        return room-- > 0;
    }
    bool wantsRawPointer(int, int) { return raw; }
    int count(char what) const
    {
        int n = 0;
        for (auto& call : calls)
            n += call.what == what;
        return n;
    }
};

struct PageRect {
    int x;
    int y;
    int width;
    int height;
};

// A drag up the GamePad shown at 0,40 427x240 (half size) of an 854x480 page, lifted at liftSpeed,
// then a second of loop passes.
void drag(PageGestures<FakeView>& gestures, FakeView& view, double liftSpeed, double startY = 300)
{
    PageRect shown { 0, 40, 427, 240 };
    auto event = [](GamePadEvent::Kind kind, int x, int y, double ms) {
        GamePadEvent event;
        event.kind = kind;
        event.x = x;
        event.y = y;
        event.time = static_cast<int64_t>(ms * 1000);
        return event;
    };
    gestures.apply(event(GamePadEvent::Kind::TouchDown, 200, startY, 0), view, shown, 854, 480);
    for (int i = 1; i <= 50; ++i) {
        gestures.apply(event(GamePadEvent::Kind::TouchMove, 200, static_cast<int>(startY) - 2 * i, i * 10.0), view, shown, 854, 480);
        if (i % 2 == 0)
            gestures.step(view, i * 10 * 1000);
    }
    auto up = event(GamePadEvent::Kind::TouchUp, 200, static_cast<int>(startY) - 100, 510);
    up.speedY = static_cast<float>(-liftSpeed);
    gestures.apply(up, view, shown, 854, 480);
    for (int ms = 516; ms < 2500; ms += 16)
        gestures.step(view, ms * 1000);
}

void pageGestures()
{
    {
        FakeView view;
        PageGestures<FakeView> gestures({ }, 1000);
        drag(gestures, view, 12);
        // A drag never reaches the page as the mouse, so it can't select text or drag a link.
        CHECK(view.count('p') == 0);
        int dragged = 0;
        int glided = 0;
        bool atFinger = true;
        for (auto& call : view.calls) {
            CHECK(call.what == 's');
            if (call.phase == Biscotti::ScrollPhase::Momentum)
                glided += call.dy;
            else
                dragged += call.dy;
            if (call.phase != Biscotti::ScrollPhase::Momentum && (call.x != 400 || call.y < 0))
                atFinger = false;
        }
        CHECK(atFinger);
        // 100 px up the GamePad less the slop, at twice the size: the view goes about 172 down.
        CHECK(dragged >= 170 && dragged <= 176);
        CHECK(glided > 200);
        CHECK(view.calls.front().phase == Biscotti::ScrollPhase::Began);
        CHECK(!gestures.layer().active());
        auto counts = gestures.takeCounts();
        CHECK(counts.drags == 1 && counts.glides == 1 && counts.taps == 0 && counts.stuck == 0);
    }
    {
        // At the end of the page the glide stops at the first scroll that goes nowhere.
        FakeView view;
        PageGestures<FakeView> gestures({ }, 1000);
        drag(gestures, view, 12);
        int all = static_cast<int>(view.calls.size());
        FakeView ended;
        ended.room = all - 10;
        PageGestures<FakeView> stopped({ }, 1000);
        drag(stopped, ended, 12);
        CHECK(static_cast<int>(ended.calls.size()) == all - 9);
        CHECK(stopped.takeCounts().stuck == 1);
    }
    {
        // The Connect window from the int40 run: drags on a page that took none of them. Every
        // scroll counts as stuck, the log names the first one once, and a glide never starts.
        std::vector<std::string> lines;
        PageGestures<FakeView>::Options options;
        options.log = [&](const char* line) { lines.push_back(line); };
        FakeView view;
        view.room = 0;
        PageGestures<FakeView> gestures({ }, 1000, options);
        for (int i = 0; i < 4; ++i)
            drag(gestures, view, 12);
        gestures.step(view, 20000 * 1000);
        int stuck = 0;
        for (auto& call : view.calls)
            stuck += call.what == 's';
        auto counts = gestures.takeCounts();
        CHECK(counts.drags == 4 && counts.stuck == stuck && counts.stuck == counts.scrolls);
        int named = 0;
        for (auto& line : lines)
            named += line.find("gestures: a scroll moved nothing: 0,") == 0 && line.find("at 400,") != std::string::npos;
        CHECK(named == 1);
    }
    {
        // A tap is a press and a release where it went down, then the leave.
        FakeView view;
        PageGestures<FakeView>::Options options;
        options.leaveAfterUp = true;
        PageGestures<FakeView> gestures({ }, 1000, options);
        PageRect shown { 0, 40, 427, 240 };
        GamePadEvent down;
        down.kind = GamePadEvent::Kind::TouchDown;
        down.x = 100;
        down.y = 140;
        gestures.apply(down, view, shown, 854, 480);
        GamePadEvent move = down;
        move.kind = GamePadEvent::Kind::TouchMove;
        move.x = 108;
        move.time = 50000;
        gestures.apply(move, view, shown, 854, 480);
        GamePadEvent up = move;
        up.kind = GamePadEvent::Kind::TouchUp;
        up.time = 90000;
        gestures.apply(up, view, shown, 854, 480);
        CHECK(view.calls.size() == 3);
        CHECK(view.calls[0].pointer == Biscotti::Pointer::Down && view.calls[0].x == 200 && view.calls[0].y == 200);
        CHECK(view.calls[1].pointer == Biscotti::Pointer::Up && view.calls[1].x == 200);
        CHECK(view.calls[2].pointer == Biscotti::Pointer::Leave);
        // A button's event isn't the layer's.
        GamePadEvent press;
        press.kind = GamePadEvent::Kind::Press;
        CHECK(!gestures.apply(press, view, shown, 854, 480));
    }
    {
        // An element that wants the mouse gets the drag as the mouse.
        FakeView view;
        view.raw = true;
        PageGestures<FakeView> gestures({ }, 1000);
        drag(gestures, view, 12);
        CHECK(view.count('s') == 0 && view.count('c') == 0);
        CHECK(view.calls.front().pointer == Biscotti::Pointer::Down && view.calls.back().pointer == Biscotti::Pointer::Up);
        CHECK(view.count('p') == 52);
        // And so does the app's own part, like a video.
        FakeView video;
        PageGestures<FakeView>::Options options;
        options.rawAt = [](int, int y) { return y > 300; };
        PageGestures<FakeView> app({ }, 1000, options);
        drag(app, video, 12);
        CHECK(video.count('s') == 0);
        FakeView above;
        PageGestures<FakeView> other({ }, 1000, options);
        drag(other, above, 12, 150);
        CHECK(above.count('p') == 0 && above.count('s') > 0);
    }
    {
        // GAMEPAD_WHEEL_AT_TOUCH=0 scrolls at the view's middle, as before.
        GestureSettings settings;
        settings.wheelAtTouch = false;
        FakeView view;
        PageGestures<FakeView> gestures(settings, 1000);
        drag(gestures, view, 12);
        CHECK(view.count('s') == 0 && view.count('c') > 10);
        // GAMEPAD_DRAG_SCROLL=0: the mouse throughout, and nothing asks the page.
        settings = { };
        settings.dragScroll = false;
        FakeView mouse;
        PageGestures<FakeView> old(settings, 1000);
        drag(old, mouse, 12);
        CHECK(mouse.count('p') == 52 && mouse.count('s') == 0);
    }
    {
        // The switches go in the log once, and the counts every 10 s that had touches.
        std::vector<std::string> lines;
        PageGestures<FakeView>::Options options;
        options.log = [&](const char* line) { lines.push_back(line); };
        FakeView view;
        PageGestures<FakeView> gestures({ }, 1000, options);
        CHECK(lines.size() == 1 && lines[0].find("gestures: drag scrolls on, axis lock on") == 0);
        drag(gestures, view, 12);
        gestures.step(view, 10500 * 1000);
        CHECK(lines.size() == 2 && lines.back() == "gestures: 10 s: 0 taps, 1 drags, 1 glides, " + std::to_string(view.calls.size()) + " scrolls (0 moved nothing), 0 touches as the mouse");
        gestures.step(view, 21000 * 1000);
        CHECK(lines.size() == 2);
    }
    {
        // A slow loop pass hands the layer its first move in one 60 px lump. Today's layer drops it
        // all as the slop; with keepFirstMove the 47 px past the 13 px slop scroll.
        auto lump = [](const GestureSettings& settings, FakeView& view) {
            PageGestures<FakeView> gestures(settings, 1000);
            PageRect shown { 0, 0, 854, 480 };
            GamePadEvent event;
            event.kind = GamePadEvent::Kind::TouchDown;
            event.x = 400;
            event.y = 300;
            gestures.apply(event, view, shown, 854, 480);
            event.kind = GamePadEvent::Kind::TouchMove;
            event.x = 404;
            event.y = 240;
            event.time = 100000;
            gestures.apply(event, view, shown, 854, 480);
            event.y = 230;
            event.time = 116000;
            gestures.apply(event, view, shown, 854, 480);
            int dy = 0;
            int dx = 0;
            for (auto& call : view.calls) {
                dy += call.dy;
                dx += call.dx;
            }
            return std::make_pair(dx, dy);
        };
        FakeView before;
        auto old = lump({ }, before);
        CHECK(old.first == 0 && old.second == 10);
        GestureSettings settings;
        settings.keepFirstMove = true;
        FakeView after;
        auto kept = lump(settings, after);
        CHECK(kept.first == 0 && kept.second == 57);
        CHECK(after.calls.front().phase == Biscotti::ScrollPhase::Began && after.calls.front().dy == 47);
        // Within the slop across stays put, so the content doesn't jump sideways.
        CHECK(after.calls.size() == 2);
    }
    {
        // With logDrags each drag gets one line once it and its glide are over.
        std::vector<std::string> lines;
        PageGestures<FakeView>::Options options;
        options.log = [&](const char* line) { lines.push_back(line); };
        options.logDrags = true;
        FakeView view;
        PageGestures<FakeView> gestures({ }, 1000, options);
        drag(gestures, view, 12);
        int drags = 0;
        std::string line;
        for (auto& each : lines) {
            if (each.find("gestures: drag of ") == 0) {
                ++drags;
                line = each;
            }
        }
        CHECK(drags == 1);
        CHECK(line.find("drag of 100 px in 510 ms, lift 12.0 px/frame, glide yes") != std::string::npos);
        CHECK(line.find("43 drag scrolls moved 43") != std::string::npos);
        CHECK(line.find("biggest step 4 px") != std::string::npos);
        CHECK(line.find("loop passes ") != std::string::npos);
        // A slow lift glides nowhere, and the line says so at the lift.
        lines.clear();
        FakeView slow;
        PageGestures<FakeView> still({ }, 1000, options);
        drag(still, slow, 1);
        line.clear();
        for (auto& each : lines)
            if (each.find("gestures: drag of ") == 0)
                line = each;
        CHECK(line.find("glide no") != std::string::npos);
        // Without logDrags there's no such line, so the other apps' logs stay as they were.
        lines.clear();
        options.logDrags = false;
        FakeView quiet;
        PageGestures<FakeView> other({ }, 1000, options);
        drag(other, quiet, 12);
        for (auto& each : lines)
            CHECK(each.find("gestures: drag of ") != 0);
    }
    {
        // The loop runs at 16 ms while a finger is down or a glide runs, 33 otherwise.
        FakeView view;
        PageGestures<FakeView> gestures({ }, 1000);
        CHECK(gestures.loopFloorMs() == 33);
        GamePadEvent down;
        down.kind = GamePadEvent::Kind::TouchDown;
        down.x = 100;
        down.y = 100;
        gestures.apply(down, view, PageRect { 0, 0, 854, 480 }, 854, 480);
        CHECK(gestures.loopFloorMs() == 16);
        // A page that isn't on the GamePad takes the touch away.
        gestures.apply(down, view, PageRect { 0, 0, 0, 0 }, 854, 480);
        CHECK(gestures.loopFloorMs() == 33);
    }
}

} // namespace

int main()
{
    taps();
    doubleTaps();
    glides();
    axisLock();
    rawMouse();
    scrollPhases();
    pressMotion();
    switches();
    indicatorFade();
    pageGestures();
    battery();
    firstMove();
    if (failures) {
        std::printf("gamepad-gesture-test: %d failed\n", failures);
        return 1;
    }
    std::printf("gamepad-gesture-test: all passed\n");
    return 0;
}
