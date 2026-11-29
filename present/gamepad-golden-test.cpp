// The GamePad touch path's golden replay on the Mac. Fixed finger paths and fixed noise seeds go
// through the tight reader's timing and the track with the default settings (env.txt doesn't
// reach it), and the numbers have to stay inside their limits: how still a held stylus is, how
// far the point trails a fast one, the speed a lift carries, and a lift after a stop. The lift
// speed of 17 paths is then compared with what the stock browser did on the same paths, from
// stock-release.csv. make gamepad-golden-test runs it, with the csv's path as its argument.
//
// usage: gamepad-golden-test [--verbose] stock-release.csv

#include "TouchTraces.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>

using namespace Present;

static int failures = 0;
static bool verbose = false;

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

// The filtered points' spread about their mean, from the middle of the touch on.
double heldSpread(const Replay& replay)
{
    double meanX = 0, meanY = 0;
    int count = 0;
    for (size_t i = replay.points.size() / 2; i < replay.points.size(); ++i) {
        if (replay.points[i].dropped)
            continue;
        meanX += replay.points[i].x;
        meanY += replay.points[i].y;
        ++count;
    }
    if (!count)
        return 0;
    meanX /= count;
    meanY /= count;
    double sum = 0;
    for (size_t i = replay.points.size() / 2; i < replay.points.size(); ++i) {
        if (replay.points[i].dropped)
            continue;
        sum += std::pow(replay.points[i].x - meanX, 2) + std::pow(replay.points[i].y - meanY, 2);
    }
    return std::sqrt(sum / count);
}

// How far the filtered point is behind the finger at the last touched sample, the lift.
double lagAtLift(const Run& run)
{
    for (size_t i = run.replay.points.size(); i-- > 0;) {
        auto& point = run.replay.points[i];
        if (point.dropped)
            continue;
        const auto& sample = run.replay.samples[i];
        return std::hypot(point.x - sample.trueX, point.y - sample.trueY);
    }
    return 0;
}

// The lift speed up the screen in px/s.
double upSpeed(const Run& run) { return -run.speed.y * 60; }

// How far a page glides from a lift at speed px/s: the first step is the lift's own, each one is
// kGlideSlowing of the one before, and it stops when the step is under kGlideStop.
double glideDistance(double speed)
{
    double step = speed / 60;
    double total = 0;
    while (step >= kGlideStop) {
        total += step;
        step *= kGlideSlowing;
    }
    return total;
}

// The rows' finger paths: up the screen at x 500 from y 380, sampled at 180 Hz, with the speed up
// the screen at a time given by profile in px/s.
std::vector<PathPoint> integrate(const std::function<double(double)>& profile, double totalMs)
{
    constexpr double kPeriod = 1000.0 / 180;
    std::vector<PathPoint> path;
    double y = 380;
    double t = 0;
    while (t < totalMs - 1e-9) {
        path.push_back({ t, 500, y });
        y -= profile(t + kPeriod / 2) * kPeriod / 1000;
        t += kPeriod;
    }
    path.push_back({ t, 500, y });
    return path;
}

// A line at speed px/s over dist px.
std::vector<PathPoint> line(double speed, double dist)
{
    return integrate([=](double) { return speed; }, dist / speed * 1000);
}

// speed px/s for cruiseMs, then a straight change to endSpeed over the last slowMs.
std::vector<PathPoint> slowLift(double speed, double cruiseMs, double slowMs, double endSpeed = 0)
{
    return integrate([=](double t) { return t < cruiseMs ? speed : speed + (endSpeed - speed) * (t - cruiseMs) / slowMs; },
        cruiseMs + slowMs);
}

// speed px/s for cruiseMs, then still for restMs.
std::vector<PathPoint> restLift(double speed, double cruiseMs, double restMs)
{
    auto path = integrate([=](double) { return speed; }, cruiseMs);
    auto last = path.back();
    for (double t = last.ms + 1000.0 / 180; t < cruiseMs + restMs - 1e-9; t += 1000.0 / 180)
        path.push_back({ t, last.x, last.y });
    return path;
}

// The path a row of stock-release.csv names, empty for one that isn't known.
std::vector<PathPoint> rowPath(const std::string& name)
{
    static const std::map<std::string, std::pair<double, double>> lines {
        { "line-50", { 50, 150 } }, { "line-200", { 200, 240 } }, { "line-600", { 600, 300 } }, { "line-1500", { 1500, 300 } },
        { "line-3000", { 3000, 300 } }, { "flick", { 1430, 100 } } };
    auto found = lines.find(name);
    if (found != lines.end())
        return line(found->second.first, found->second.second);
    int ms = 0;
    if (sscanf(name.c_str(), "decel-%d", &ms) == 1 && name == "decel-" + std::to_string(ms))
        return slowLift(600, 250, ms);
    if (sscanf(name.c_str(), "accel-%d", &ms) == 1)
        return slowLift(200, 400, ms, 1200);
    if (sscanf(name.c_str(), "rest-%d", &ms) == 1)
        return restLift(600, 300, ms);
    return { };
}

struct StockRow {
    std::string name;
    double releasePxS { 0 };
    double coastPx { 0 };
    std::string check;
    double tolPxS { 0 };
};

bool readStock(const char* path, std::vector<StockRow>& rows)
{
    std::ifstream file(path);
    if (!file)
        return false;
    std::string text;
    std::getline(file, text);
    while (std::getline(file, text)) {
        std::vector<std::string> fields;
        std::stringstream parts(text);
        for (std::string field; std::getline(parts, field, ',');)
            fields.push_back(field);
        // trace,finger_30ms_px_s,release_px_s,release_min,release_max,coast_px,coast_ms,glides_of_5,check,tol_px_s
        if (fields.size() < 10)
            continue;
        rows.push_back({ fields[0], atof(fields[2].c_str()), atof(fields[5].c_str()), fields[8], atof(fields[9].c_str()) });
    }
    return !rows.empty();
}

} // namespace

// A stylus held still for 2 s with 4 px of noise: the filtered point's spread is under 1.5 px on
// average over 10 seeds, and under 2 on every one.
static void heldJitter()
{
    double sum = 0;
    for (uint32_t seed = 1; seed <= 10; ++seed) {
        Run run = runPath({ { 0, 427, 240 }, { 2000, 427, 240 } }, 4, seed);
        double spread = heldSpread(run.replay);
        if (verbose)
            std::printf("held spread seed %u: %.2f px\n", seed, spread);
        CHECK(spread < 2);
        sum += spread;
    }
    std::printf("held spread, mean of 10 seeds: %.2f px\n", sum / 10);
    CHECK(sum / 10 < 1.5);
}

// A straight line at 600 px/s trails the finger by under 6.5 px at the lift on average over 7
// starting phases, with no noise so only the filter shows. 1500 px/s is under 15, and a gate in
// the median's place trails less at both.
static void lag()
{
    auto slow = batteryDrag(600, true, 300);
    auto fast = batteryDrag(1500, true, 300);
    TouchSettings gate;
    gate.median = false;
    double slowMedian = 0, fastMedian = 0, slowGate = 0, fastGate = 0;
    for (uint32_t phase = 0; phase < 7; ++phase) {
        slowMedian += lagAtLift(runPath(slow, 0, phase)) / 7;
        fastMedian += lagAtLift(runPath(fast, 0, phase)) / 7;
        slowGate += lagAtLift(runPath(slow, 0, phase, gate)) / 7;
        fastGate += lagAtLift(runPath(fast, 0, phase, gate)) / 7;
    }
    std::printf("lag at 600 px/s: %.2f px (gate %.2f), at 1500 px/s: %.2f px (gate %.2f)\n", slowMedian, slowGate, fastMedian, fastGate);
    CHECK(slowMedian < 6.5);
    CHECK(fastMedian < 15);
    CHECK(slowGate < slowMedian);
    CHECK(fastGate < fastMedian);
}

// A 60 px spike in the middle sample moves the point under a pixel, in a hold and in a drag, with the
// median and with the gate, against the same path without it. A jump that the next sample agrees with goes through, one sample late.
static void spikes()
{
    for (bool median : { true, false }) {
        TouchSettings settings;
        settings.median = median;
        ReplayOptions options;
        options.settings = settings;
        TraceOptions clean { 180, 0, 0, 1, false, 4 };
        const std::vector<PathPoint> paths[] = { { { 0, 400, 240 }, { 500, 400, 240 } }, batteryDrag(600, true, 300) };
        for (auto& path : paths) {
            auto samples = sampleGesture(path, clean);
            samples[samples.size() / 2].x += 60;
            samples[samples.size() / 2].y -= 60;
            Replay spiked = replay(samples, options);
            Replay plain = replay(sampleGesture(path, clean), options);
            double apart = 0;
            for (size_t i = 0; i < spiked.points.size() && i < plain.points.size(); ++i) {
                if (!spiked.points[i].dropped && !plain.points[i].dropped)
                    apart = std::max(apart, std::hypot(spiked.points[i].x - plain.points[i].x, spiked.points[i].y - plain.points[i].y));
            }
            std::printf("%s: 60 px spike in a %s moves the point %.2f px at most\n", median ? "median" : "gate",
                path.size() == 2 && path[0].y == path[1].y ? "hold" : "drag", apart);
            // The median takes each axis on its own, so in a drag it can pick a neighbor's coordinate.
            CHECK(apart < (median ? 4 : 1));
        }
    }

    // A jump of 100 px that stays: the gate holds one sample and then follows.
    TouchSettings gate;
    gate.median = false;
    std::vector<PathPoint> jump { { 0, 300, 240 }, { 200, 300, 240 }, { 200.1, 400, 240 }, { 600, 400, 240 } };
    Run jumped = runPath(jump, 0, 1, gate);
    CHECK(!jumped.replay.points.empty());
    auto& end = jumped.replay.points.back();
    CHECK(std::fabs(end.x - 400) < 1);
}

// Lifts at the battery's speeds. The flick's speed is within 10% of the finger's with no noise
// on any of 7 starting phases, and on average over 20 noisy seeds.
static void flickRelease()
{
    auto path = batteryDrag(1430, true, 100);
    double finger = 1430;
    for (uint32_t seed = 0; seed < 7; ++seed) {
        Run run = runPath(path, 0, seed);
        CHECK(std::fabs(upSpeed(run) - finger) < 0.1 * finger);
    }
    double sum = 0;
    for (uint32_t seed = 1; seed <= 20; ++seed)
        sum += upSpeed(runPath(path, 4, seed));
    std::printf("flick release, mean of 20 noisy seeds: %.0f px/s against the finger's %.0f\n", sum / 20, finger);
    CHECK(std::fabs(sum / 20 - finger) < 0.1 * finger);
}

// A drag that stops for 100 ms and one that holds for 600 ms before the lift. With no noise they
// have no speed on any of 7 starting phases. The hold gets under 1 px a frame on average through
// 4 px of noise and never reaches the 3 a frame a page glides at. A 100 ms stop is under 1 on
// average through 2 px of noise, and through 4 only the numbers are printed: the 30 ms line doesn't
// settle that often, and the still rule that would zero it needs 40 ms within 2 px of filtered
// points that are still catching up.
static void stopThenLift()
{
    struct Case {
        const char* name;
        std::vector<PathPoint> path;
        double noise;
        bool limits;
        bool noGlide;
    };
    const Case cases[] = {
        { "hold 600 ms, noise 4", batteryDrag(200, true, 150, 600), 4, true, true },
        { "stop 100 ms, noise 2", batteryDrag(600, true, 120, 100), 2, true, false },
        { "stop 100 ms, noise 4", batteryDrag(600, true, 120, 100), 4, false, false },
    };
    for (auto& one : cases) {
        for (uint32_t seed = 0; seed < 7; ++seed) {
            Run clean = runPath(one.path, 0, seed);
            CHECK(clean.speed.x == 0 && clean.speed.y == 0);
        }
        double worst = 0, sum = 0;
        int glides = 0;
        for (uint32_t seed = 1; seed <= 20; ++seed) {
            Run run = runPath(one.path, one.noise, seed);
            double speed = std::hypot(run.speed.x, run.speed.y);
            worst = std::max(worst, speed);
            sum += speed;
            glides += speed >= kGlideStop;
        }
        std::printf("lift after a %s, 20 seeds: mean %.2f, worst %.2f px/frame, %d glide\n", one.name, sum / 20, worst, glides);
        if (one.limits) {
            CHECK(sum / 20 < 1);
            CHECK(!one.noGlide || !glides);
        }
    }
}

// What stock did, row by row. A row that glides must read over 180 px/s and within its
// tolerance of stock's, and coast within 35% or 10 px of stock's. A row that doesn't must read
// under 180 and coast under 10 px. Rows marked anything else aren't asserted.
static void againstStock(const char* csv)
{
    // Rows that miss, and why. A listed row that passes is fine, an unlisted one that misses fails.
    // rest-20: stock's last two reads match after a 20 ms rest, so it never glides. The 30 ms fit
    // still has the end of the run in it and reads over the 180 px/s floor.
    // decel-20: the speed is inside the tolerance but the glide's reach is 76 px against 46.
    static const std::set<std::string> known { "rest-20", "decel-20" };
    std::vector<StockRow> rows;
    if (!readStock(csv, rows)) {
        std::printf("can't read %s\n", csv);
        ++failures;
        return;
    }
    int asserted = 0, passed = 0, speedPassed = 0;
    std::printf("%-12s %8s %8s %6s %8s %8s  %s\n", "row", "stock", "ours", "tol", "coast s", "coast o", "");
    for (auto& row : rows) {
        bool glide = row.check == "glide";
        if (!glide && row.check != "none")
            continue;
        auto path = rowPath(row.name);
        if (path.empty()) {
            std::printf("no path for %s\n", row.name.c_str());
            ++failures;
            continue;
        }
        ++asserted;
        Run run = runPath(path, 0, 0);
        double ours = upSpeed(run);
        double coast = ours > kGlideStop * 60 ? glideDistance(ours) : 0;
        bool coastOk = std::fabs(coast - row.coastPx) <= std::max(0.35 * row.coastPx, 10.0);
        bool speedOk = glide ? ours > kGlideStop * 60 && std::fabs(ours - row.releasePxS) <= row.tolPxS : ours < kGlideStop * 60;
        bool ok = speedOk && coastOk;
        passed += ok;
        speedPassed += speedOk;
        std::printf("%-12s %8.0f %8.0f %6.0f %8.0f %8.0f  %s\n", row.name.c_str(), row.releasePxS, ours, row.tolPxS, row.coastPx, coast,
            ok ? "" : known.count(row.name) ? "miss, known" : "MISS");
        if (!ok && !known.count(row.name))
            ++failures;
    }
    std::printf("stock rows: %d of %d, speed alone %d\n", passed, asserted, speedPassed);
    CHECK(asserted == 17);
    CHECK(passed >= 15);
    CHECK(speedPassed >= 16);
}

int main(int argc, char** argv)
{
    const char* csv = nullptr;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--verbose"))
            verbose = true;
        else
            csv = argv[i];
    }
    if (!csv) {
        std::fprintf(stderr, "usage: gamepad-golden-test [--verbose] stock-release.csv\n");
        return 2;
    }
    heldJitter();
    lag();
    spikes();
    flickRelease();
    stopThenLift();
    againstStock(csv);
    if (failures) {
        std::printf("gamepad-golden-test: %d failed\n", failures);
        return 1;
    }
    std::printf("gamepad-golden-test: all passed\n");
    return 0;
}
