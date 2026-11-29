// WiimoteRumble and WiimoteHover on the Mac with a fake clock: each named pulse's on and off times at
// a 5 ms step like the input thread's and at the frame edges, the hard limits, the gate (switch, video,
// a device with no motor, the running pattern, the stronger kind going through), a pulse that's
// stopped, and the hover target changes.
// make wiimote-rumble-test runs it.

#include "WiimoteRumble.h"

#include <cstdio>
#include <vector>

using namespace Present;
using namespace WiimoteRumbleTuning;

static int failures = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);   \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

constexpr int64_t kMs = 1000;
constexpr int64_t kStep = 5 * kMs;

struct Run {
    // Each on and off edge, as a step loop would turn the motor.
    std::vector<int64_t> edges;
    int64_t onTime { 0 };
};

// Steps channel's motor from start for duration, every kStep.
static Run play(WiimoteRumble& rumble, int channel, int64_t start, int64_t duration)
{
    Run run;
    bool on = false;
    for (int64_t t = start; t <= start + duration; t += kStep) {
        bool now = rumble.motor(channel, t);
        if (now != on)
            run.edges.push_back(t - start);
        if (now)
            run.onTime += kStep;
        on = now;
    }
    return run;
}

static void patterns()
{
    // The Menu's hover: 1011 over 12 frames, on 33 ms, off 17 ms, on 17 ms, quiet to 200 ms.
    WiimotePulse hover = wiimotePulse(WiimoteRumbleKind::Hover);
    CHECK(hover.frames == 12 && hover.mask == 0xb);
    CHECK(wiimotePulseLength(hover) == 200 * kMs);
    WiimotePulse select = wiimotePulse(WiimoteRumbleKind::Select);
    CHECK(select.on == kSelectOn && select.count == 1 && !select.frames);
    WiimotePulse error = wiimotePulse(WiimoteRumbleKind::Error);
    CHECK(error.count == 2 && error.off > 0);
    WiimotePulse connect = wiimotePulse(WiimoteRumbleKind::Connect);
    CHECK(connect.frames == 10 && connect.mask == 0x3de);
    CHECK(wiimotePulseLength(connect) == 166667);

    WiimoteRumble rumble;
    CHECK(rumble.start(0, WiimoteRumbleKind::Hover, hover, 1000 * kMs, true, false));
    CHECK(rumble.endsAt(0) == 1200 * kMs);
    Run run = play(rumble, 0, 1000 * kMs, 500 * kMs);
    // Steps are 5 ms, so an edge lands on the first step at or after the pattern's own.
    CHECK(run.edges.size() == 4 && run.edges[0] == 0 && run.edges[1] == 35 * kMs && run.edges[2] == 50 * kMs
        && run.edges[3] == 70 * kMs);
    CHECK(!rumble.running(0));
    // Sampled just after each frame's start: on in frames 0, 1 and 3 only.
    CHECK(rumble.start(0, WiimoteRumbleKind::Hover, hover, 2000 * kMs, true, false));
    int on = 0;
    for (int frame = 0; frame < 12; ++frame) {
        bool m = rumble.motor(0, 2000 * kMs + frame * 1000000 / 60 + 100);
        on += m;
        CHECK(m == (frame == 0 || frame == 1 || frame == 3));
    }
    CHECK(on == 3 && !rumble.motor(0, 2200 * kMs));

    // The connect pulse: 8 of its 10 frames on, the first frame and the sixth off.
    CHECK(rumble.start(0, WiimoteRumbleKind::Connect, connect, 3000 * kMs, true, false));
    on = 0;
    for (int frame = 0; frame < 10; ++frame) {
        bool m = rumble.motor(0, 3000 * kMs + frame * 1000000 / 60 + 100);
        on += m;
        CHECK(m == (frame != 0 && frame != 5));
    }
    CHECK(on == 8 && !rumble.motor(0, 3170 * kMs));

    CHECK(rumble.start(1, WiimoteRumbleKind::Error, error, 4000 * kMs, true, false));
    CHECK(rumble.endsAt(1) == 4000 * kMs + 2 * kErrorOn + kErrorOff);
    run = play(rumble, 1, 4000 * kMs, 500 * kMs);
    CHECK(run.edges.size() == 4 && run.edges[1] == kErrorOn && run.edges[2] == kErrorOn + kErrorOff
        && run.edges[3] == 2 * kErrorOn + kErrorOff);
    CHECK(run.onTime == 2 * kErrorOn);
    CHECK(rumble.endsAt(1) == 0);
}

// No pulse past the limits, whatever is asked.
static void limits()
{
    WiimotePulse wild { 10000 * kMs, 10000 * kMs, 200, 0, 0 };
    WiimotePulse safe = wiimoteSafePulse(wild);
    CHECK(safe.on == kMostOn && safe.off == kMostOff && safe.count == kMostCount);
    CHECK(wiimoteSafePulse({ -5, -5, 1, 0, 0 }).count == 0);
    CHECK(wiimoteSafePulse({ 0, 10, 3, 0, 0 }).count == 0);
    // A pattern is cut to kMostFrames and to the bits it has, and one with no bit on does nothing.
    WiimotePulse longer = wiimoteSafePulse({ 0, 0, 0, 0xffffffffu, 31 });
    CHECK(longer.frames == kMostFrames && longer.mask == 0xfff);
    CHECK(wiimoteSafePulse({ 0, 0, 0, 0x800, 12 }).frames == 12);
    CHECK(wiimoteSafePulse({ 0, 0, 0, 0x1000, 12 }).frames == 0);

    WiimoteRumble rumble;
    CHECK(rumble.start(0, WiimoteRumbleKind::Error, wild, 0, true, false));
    Run run = play(rumble, 0, 0, 10000 * kMs);
    CHECK(run.onTime <= kMostCount * kMostOn);
    for (size_t i = 0; i + 1 < run.edges.size(); i += 2)
        CHECK(run.edges[i + 1] - run.edges[i] <= kMostOn);
    CHECK(!rumble.running(0) && !rumble.motor(0, 20000 * kMs));
    CHECK(rumble.start(0, WiimoteRumbleKind::Error, { 0, 0, 0, 0xffffffffu, 31 }, 30000 * kMs, true, false));
    run = play(rumble, 0, 30000 * kMs, 2000 * kMs);
    CHECK(run.edges.size() == 2 && run.edges[1] == 200 * kMs);

    // A pulse with nothing in it doesn't start.
    CHECK(!rumble.start(0, WiimoteRumbleKind::Select, { 0, 0, 1, 0, 0 }, 0, true, false));
    CHECK(!rumble.start(9, WiimoteRumbleKind::Select, wiimotePulse(WiimoteRumbleKind::Select), 0, true, false));
    CHECK(!rumble.start(-1, WiimoteRumbleKind::Select, wiimotePulse(WiimoteRumbleKind::Select), 0, true, false));
    CHECK(!rumble.motor(9, 0) && !rumble.running(-1));
}

static void gate()
{
    WiimotePulse hover = wiimotePulse(WiimoteRumbleKind::Hover);
    WiimotePulse select = wiimotePulse(WiimoteRumbleKind::Select);
    WiimotePulse connect = wiimotePulse(WiimoteRumbleKind::Connect);
    WiimotePulse error = wiimotePulse(WiimoteRumbleKind::Error);
    WiimoteRumble rumble;
    // Off, during a video, and a device with no motor.
    CHECK(!rumble.start(0, WiimoteRumbleKind::Hover, hover, 0, false, false));
    CHECK(!rumble.start(0, WiimoteRumbleKind::Error, error, 0, true, true));
    CHECK(!rumble.start(0, WiimoteRumbleKind::Hover, hover, 0, true, false, false));
    CHECK(!rumble.running(0));

    // A hover while the last pattern runs is dropped, so hovers are 200 ms apart at the least.
    int64_t t = 1000 * kMs;
    CHECK(rumble.start(0, WiimoteRumbleKind::Hover, hover, t, true, false));
    CHECK(!rumble.start(0, WiimoteRumbleKind::Hover, hover, t + 100 * kMs, true, false));
    CHECK(!rumble.start(0, WiimoteRumbleKind::Hover, hover, t + 199 * kMs, true, false));
    CHECK(rumble.start(0, WiimoteRumbleKind::Hover, hover, t + 200 * kMs, true, false));
    // The window counts from the last one that went through.
    CHECK(!rumble.start(0, WiimoteRumbleKind::Hover, hover, t + 200 * kMs + 150 * kMs, true, false));
    // Nothing is held back once the pattern is over, even when motor() never ran to clear it.
    CHECK(rumble.start(0, WiimoteRumbleKind::Hover, hover, t + 5000 * kMs, true, false));

    // A stronger kind replaces the running one, a weaker or equal one doesn't.
    t = 10000 * kMs;
    CHECK(rumble.start(0, WiimoteRumbleKind::Hover, hover, t, true, false));
    CHECK(rumble.start(0, WiimoteRumbleKind::Select, select, t + 10 * kMs, true, false));
    // The select replaced the running hover: on for the select's time from its start.
    Run run = play(rumble, 0, t + 10 * kMs, 300 * kMs);
    CHECK(run.edges.size() == 2 && run.edges[1] == kSelectOn);
    t = 11000 * kMs;
    CHECK(rumble.start(0, WiimoteRumbleKind::Select, select, t, true, false));
    CHECK(!rumble.start(0, WiimoteRumbleKind::Hover, hover, t + 10 * kMs, true, false));
    CHECK(rumble.start(0, WiimoteRumbleKind::Connect, connect, t + 20 * kMs, true, false));
    CHECK(!rumble.start(0, WiimoteRumbleKind::Select, select, t + 30 * kMs, true, false));
    CHECK(rumble.start(0, WiimoteRumbleKind::Error, error, t + 40 * kMs, true, false));
    CHECK(!rumble.start(0, WiimoteRumbleKind::Connect, connect, t + 50 * kMs, true, false));
    CHECK(!rumble.start(0, WiimoteRumbleKind::Error, error, t + 60 * kMs, true, false));

    // Channels don't hold each other back.
    CHECK(rumble.start(1, WiimoteRumbleKind::Hover, hover, t + 65 * kMs, true, false));
    CHECK(rumble.running(0) && rumble.running(1));

    // stop and stopAll end a pulse at once.
    rumble.stop(0);
    CHECK(!rumble.running(0) && !rumble.motor(0, t + 70 * kMs));
    CHECK(rumble.motor(1, t + 70 * kMs));
    rumble.stopAll();
    CHECK(!rumble.motor(1, t + 75 * kMs));
}

static void hover()
{
    WiimoteHover h;
    bool entered = true;
    // Nothing to nothing isn't a change.
    CHECK(!h.update(0, 0, entered) && !entered);
    CHECK(h.update(0, 7, entered) && entered && h.target() == 7 && h.channel() == 0);
    CHECK(!h.update(0, 7, entered) && !entered);
    CHECK(h.update(0, 8, entered) && entered);
    CHECK(h.update(0, 0, entered) && !entered && h.target() == 0);
    CHECK(h.update(0, 8, entered) && entered);
    // Another remote takes the pointer over the same thing: its own hover.
    CHECK(h.update(1, 8, entered) && entered && h.channel() == 1);
    // Taken over where there's nothing: no change to report.
    CHECK(!h.update(2, 0, entered) && !entered && h.channel() == 2);
    CHECK(h.update(2, 3, entered) && entered);
    CHECK(h.clear() && h.target() == 0 && h.channel() == -1);
    CHECK(!h.clear());
}

int main()
{
    patterns();
    limits();
    gate();
    hover();
    if (failures) {
        std::printf("%d failed\n", failures);
        return 1;
    }
    std::printf("wiimote rumble: all passed\n");
    return 0;
}
