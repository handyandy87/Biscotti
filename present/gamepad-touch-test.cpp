// The touch track's filter and lift speed on the Mac, with synthetic stylus traces read the way the
// tight reader reads them: a held point with panel noise, a fast straight line, a spike, and lifts
// at a steady speed, slowing, noisy, after a stop and with a flicker. make gamepad-touch-test runs
// it.

#include "TouchTraces.h"

#include <cstdio>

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

struct Run {
    Replay replay;
    TouchSpeed speed;
    bool lifted { false };
};

Run runPath(const std::vector<PathPoint>& path, double noise, uint32_t seed, const TouchSettings& settings = { })
{
    TraceOptions trace;
    trace.noise = noise;
    trace.seed = seed;
    trace.phaseMs = (seed % 7) * 0.7;
    ReplayOptions options;
    options.settings = settings;
    Run run;
    run.replay = replay(sampleGesture(path, trace), options);
    for (auto& event : run.replay.events) {
        if (event.kind == GamePadEvent::Kind::TouchUp) {
            run.lifted = true;
            run.speed.x = event.speedX;
            run.speed.y = event.speedY;
        }
    }
    return run;
}

// The spread of points about their mean, raw or filtered, over the touched samples from first on.
double spread(const Replay& replay, bool filtered, size_t first)
{
    double meanX = 0, meanY = 0;
    int count = 0;
    for (size_t i = first; i < replay.points.size(); ++i) {
        auto& point = replay.points[i];
        if (point.dropped)
            continue;
        meanX += filtered ? point.x : point.rawX;
        meanY += filtered ? point.y : point.rawY;
        ++count;
    }
    if (!count)
        return 0;
    meanX /= count;
    meanY /= count;
    double sum = 0;
    for (size_t i = first; i < replay.points.size(); ++i) {
        auto& point = replay.points[i];
        if (point.dropped)
            continue;
        double dx = (filtered ? point.x : point.rawX) - meanX;
        double dy = (filtered ? point.y : point.rawY) - meanY;
        sum += dx * dx + dy * dy;
    }
    return std::sqrt(sum / count);
}

} // namespace

// A stylus held still for 2 s with 4 px of noise: the filtered point moves well under a third of
// what the raw one does.
static void heldShake()
{
    for (uint32_t seed = 1; seed <= 10; ++seed) {
        Run run = runPath({ { 0, 427, 240 }, { 2000, 427, 240 } }, 4, seed);
        size_t half = run.replay.points.size() / 2;
        double raw = spread(run.replay, false, half);
        double filtered = spread(run.replay, true, half);
        CHECK(raw > 4);
        CHECK(filtered < raw / 3);
        CHECK(run.lifted && run.speed.x == 0 && run.speed.y == 0);
    }
}

// A straight line at 1500 px/s, with no noise so only the lag shows. With the starting numbers the
// filtered point falls up to 40 px behind as the filter's speed estimate catches up, is under 25
// behind when the finger stops, and comes level within 0.15 s. Unfiltered, a sample's timing alone
// keeps it within 8.
static void fastLine()
{
    auto path = batteryDrag(1500, true, 300, 150);
    double moveEnd = path[1].ms;
    Run run = runPath(path, 0, 1);
    double worst = 0, atStop = 0;
    for (size_t i = 0; i < run.replay.points.size(); ++i) {
        auto& point = run.replay.points[i];
        auto truth = pathAt(path, run.replay.samples[i].ms);
        double behind = std::hypot(point.x - truth.x, point.y - truth.y);
        worst = std::max(worst, behind);
        if (run.replay.samples[i].ms <= moveEnd)
            atStop = behind;
    }
    CHECK(worst < 40);
    CHECK(atStop < 25);
    auto& last = run.replay.points.back();
    CHECK(std::hypot(last.x - path.back().x, last.y - path.back().y) < 1);

    TouchSettings off;
    off.filter = false;
    Run raw = runPath(path, 0, 1, off);
    for (size_t i = 0; i < raw.replay.points.size(); ++i) {
        auto& point = raw.replay.points[i];
        auto truth = pathAt(path, raw.replay.samples[i].ms);
        CHECK(std::hypot(point.x - truth.x, point.y - truth.y) < 8);
    }
}

// One sample 60 px off in a held trace: the median takes it out, and the filtered point never
// moves more than a pixel.
static void spike()
{
    auto samples = sampleGesture({ { 0, 400, 240 }, { 500, 400, 240 } }, { 180, 0, 0, 1, false, 4 });
    samples[40].x += 60;
    samples[40].y -= 60;
    Replay replayed = replay(samples, { });
    for (auto& point : replayed.points)
        CHECK(std::hypot(point.x - 400, point.y - 240) < 1);
    CHECK(replayed.points[40].rawX == 460);
}

// The estimator alone, at a steady 600 px/s with exact times: 10 px a frame, within 3%, through 6
// points, the ones of the last 30 ms.
static void steadySpeed()
{
    TouchVelocity velocity;
    for (int i = 0; i < 40; ++i) {
        double ms = i * 1000.0 / 180;
        double x = 100 + 0.6 * ms;
        velocity.add(ms, x, 200, x, 200, false);
    }
    auto speed = velocity.release({ });
    CHECK(std::fabs(speed.x - 10) < 0.3);
    CHECK(std::fabs(speed.y) < 0.01);
    CHECK(speed.points == 6);
}

// Through the reader's timing and the track, a steady 600 px/s down: within 12% with no noise on
// any of 7 starting phases, since a read's samples are timed to the read and 30 ms is six of them,
// and within 10% on average over 20 noisy seeds with each one within 6 px a frame.
static void steadyThroughTrack()
{
    auto path = batteryDrag(600, false, 300);
    for (uint32_t phase = 0; phase < 7; ++phase) {
        Run clean = runPath(path, 0, phase);
        CHECK(std::fabs(clean.speed.y - 10) < 1.2);
    }
    double sum = 0;
    for (uint32_t seed = 1; seed <= 20; ++seed) {
        Run run = runPath(path, 4, seed);
        CHECK(std::fabs(run.speed.y - 10) < 6);
        sum += run.speed.y;
    }
    CHECK(std::fabs(sum / 20 - 10) < 1);
}

// A stylus going 1200 px/s that slows to 300 over its last 80 ms: the speed comes out between the
// two, under the old single last delta's worst case of the full speed.
static void slowingLift()
{
    std::vector<PathPoint> path { { 0, 500, 100 } };
    double ms = 200, y = 100 + 1.2 * 200;
    path.push_back({ ms, 500, y });
    for (int step = 1; step <= 8; ++step) {
        double speed = 1.2 - 0.9 * step / 8;
        ms += 10;
        y += speed * 10;
        path.push_back({ ms, 500, y });
    }
    for (uint32_t seed = 1; seed <= 10; ++seed) {
        Run run = runPath(path, 4, seed);
        CHECK(run.speed.y > 300 / 60.0 - 1);
        CHECK(run.speed.y < 1200 / 60.0);
    }
}

// A fast lift through noise: the battery's flick, 1430 px/s for 100 px. Over 20 seeds the speed is
// within 15% of the finger's on average and each within 9 px a frame of it.
static void noisyLift()
{
    auto path = batteryDrag(1430, true, 100);
    double finger = -1430 / 60.0;
    double sum = 0;
    for (uint32_t seed = 1; seed <= 20; ++seed) {
        Run run = runPath(path, 4, seed);
        CHECK(std::fabs(run.speed.y - finger) < 9);
        sum += run.speed.y;
    }
    CHECK(std::fabs(sum / 20 - finger) < 0.15 * -finger);
}

// Moving, then held 100 ms before the lift: no speed to fling with. Through noise it depends on
// how much noise, which gamepad-golden-test measures.
static void stopThenLift()
{
    auto path = batteryDrag(600, true, 120, 100);
    for (uint32_t seed = 1; seed <= 10; ++seed) {
        Run clean = runPath(path, 0, seed);
        CHECK(clean.speed.x == 0 && clean.speed.y == 0);
    }

    // The estimator alone: 50 ms held within 2 px after a move is still.
    TouchVelocity velocity;
    for (int i = 0; i < 30; ++i) {
        double ms = i * 5.0;
        double x = ms < 100 ? ms : 100 + (i % 2);
        velocity.add(ms, x, 0, x, 0, false);
    }
    auto speed = velocity.release({ });
    CHECK(speed.still && speed.x == 0);
}

// A last sample that flickered is left out: here its X would turn a steady line around.
static void flickerAtLift()
{
    TouchVelocity velocity;
    for (int i = 0; i < 20; ++i)
        velocity.add(i * 5.0, i * 5.0, 0, i * 5.0, 0, false);
    velocity.add(100, 0, 0, 0, 0, true);
    auto speed = velocity.release({ });
    CHECK(std::fabs(speed.x - kFrameMs) < 0.05);

    auto path = batteryDrag(600, false, 300);
    TraceOptions trace;
    trace.noise = 0;
    trace.flicker = true;
    Replay replayed = replay(sampleGesture(path, trace), { });
    CHECK(!replayed.events.empty() && replayed.events.back().kind == GamePadEvent::Kind::TouchUp);
    if (!replayed.events.empty())
        CHECK(std::fabs(replayed.events.back().speedY - 10) < 0.3);
}

// The switches as env.txt sets them.
static void switches()
{
    CHECK(TouchSettings::notOff(nullptr) && TouchSettings::notOff("1") && !TouchSettings::notOff("0"));
    CHECK(TouchSettings::number("2.5", 1, false) == 2.5);
    CHECK(TouchSettings::number("0", 1, false) == 1 && TouchSettings::number("0", 1, true) == 0);
    CHECK(TouchSettings::number("x", 1, true) == 1 && TouchSettings::number("-1", 1, true) == 1);
    CHECK(TouchSettings::number("", 3, true) == 3 && TouchSettings::number(nullptr, 3, true) == 3);
}

int main()
{
    heldShake();
    fastLine();
    spike();
    steadySpeed();
    steadyThroughTrack();
    slowingLift();
    noisyLift();
    stopThenLift();
    flickerAtLift();
    switches();
    if (failures) {
        std::printf("gamepad-touch-test: %d failed\n", failures);
        return 1;
    }
    std::printf("gamepad-touch-test: all passed\n");
    return 0;
}
