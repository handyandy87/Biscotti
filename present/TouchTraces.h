// Stylus traces for the Mac: finger paths, sampled the way the GamePad's panel sends them with noise
// on top, then read the way GamePadInput's tight reader reads them, through GamePadFeed. The touch
// tests and gamepad-replay both use it, so their numbers are the same numbers.

#pragma once

#include "GamePadInput.h"

#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace Present {

// A finger's path: where it is at ms, straight between points. It goes down at the first point and
// lifts at the last.
struct PathPoint {
    double ms;
    double x;
    double y;
};

struct Gesture {
    std::string name;
    std::vector<PathPoint> path;
};

// A drag at speed px/s over distance px up or down the 500 column, held hold ms at the end, as the
// Cemu gesture battery draws them.
inline std::vector<PathPoint> batteryDrag(double speed, bool up, double distance, double hold = 0)
{
    double y0 = up ? 380 : 120;
    double y1 = up ? y0 - distance : y0 + distance;
    double ms = distance / speed * 1000;
    std::vector<PathPoint> path { { 0, 500, y0 }, { ms, 500, y1 } };
    if (hold > 0)
        path.push_back({ ms + hold, 500, y1 });
    return path;
}

// The Cemu gesture battery's finger paths, plus a 2 s hold in the middle of the screen.
inline std::vector<Gesture> batteryGestures()
{
    std::vector<Gesture> gestures;
    const std::pair<double, double> drags[] = { { 50, 150 }, { 200, 240 }, { 600, 300 }, { 1500, 300 } };
    for (auto [speed, distance] : drags) {
        for (bool up : { true, false })
            gestures.push_back({ std::string("drag-") + (up ? "up-" : "down-") + std::to_string(static_cast<int>(speed)),
                batteryDrag(speed, up, distance) });
    }
    for (bool up : { true, false })
        gestures.push_back({ std::string("flick-") + (up ? "up" : "down"), batteryDrag(1430, up, 100) });
    gestures.push_back({ "drag-hold-release", batteryDrag(200, true, 150, 600) });
    for (int ms : { 30, 80, 150, 300, 800 })
        gestures.push_back({ "tap-" + std::to_string(ms), { { 0, 250, 100 }, { static_cast<double>(ms), 250, 100 } } });
    gestures.push_back({ "hold", { { 0, 427, 240 }, { 2000, 427, 240 } } });
    return gestures;
}

// Where the path is at ms.
inline PathPoint pathAt(const std::vector<PathPoint>& path, double ms)
{
    if (ms <= path.front().ms)
        return path.front();
    for (size_t i = 1; i < path.size(); ++i) {
        if (ms <= path[i].ms) {
            auto& a = path[i - 1];
            auto& b = path[i];
            double f = b.ms > a.ms ? (ms - a.ms) / (b.ms - a.ms) : 1;
            return { ms, a.x + f * (b.x - a.x), a.y + f * (b.y - a.y) };
        }
    }
    return path.back();
}

// The finger's speed as it lifts, in px a 60 Hz frame: its last stretch's.
inline PathPoint pathLiftSpeed(const std::vector<PathPoint>& path)
{
    if (path.size() < 2)
        return { 0, 0, 0 };
    auto& a = path[path.size() - 2];
    auto& b = path.back();
    double ms = b.ms - a.ms;
    if (ms <= 0)
        return { 0, 0, 0 };
    return { 0, (b.x - a.x) / ms * kFrameMs, (b.y - a.y) / ms * kFrameMs };
}

// xorshift and Box-Muller, so a seed gives the same trace on every machine.
class TraceNoise {
public:
    explicit TraceNoise(uint32_t seed) : m_state(seed ? seed : 1) { }

    double uniform()
    {
        m_state ^= m_state << 13;
        m_state ^= m_state >> 17;
        m_state ^= m_state << 5;
        return (m_state + 0.5) / 4294967296.0;
    }

    double gaussian(double sigma)
    {
        return sigma * std::sqrt(-2 * std::log(uniform())) * std::cos(2 * 3.14159265358979323846 * uniform());
    }

private:
    uint32_t m_state;
};

// One panel sample: what VPAD hands back and where the finger really was.
struct TraceSample {
    double ms { 0 };
    bool touched { false };
    uint16_t validity { 0 };
    int x { 0 };
    int y { 0 };
    double trueX { 0 };
    double trueY { 0 };
};

struct TraceOptions {
    // The panel's samples a second, and the first one's offset from the touch-down.
    double rate { 180 };
    double phaseMs { 0 };
    // Gaussian, its standard deviation in px.
    double noise { 4 };
    uint32_t seed { 1 };
    // The last touched sample has X invalid and its X wild, as a lift that flickers.
    bool flicker { false };
    // Untouched samples after the lift.
    int after { 6 };
};

// path sampled the way the panel sends it.
inline std::vector<TraceSample> sampleGesture(const std::vector<PathPoint>& path, const TraceOptions& options)
{
    std::vector<TraceSample> samples;
    TraceNoise noise(options.seed);
    double step = 1000 / options.rate;
    double ms = path.front().ms + options.phaseMs;
    for (; ms <= path.back().ms; ms += step) {
        auto at = pathAt(path, ms);
        TraceSample sample;
        sample.ms = ms;
        sample.touched = true;
        sample.trueX = at.x;
        sample.trueY = at.y;
        sample.x = static_cast<int>(std::lround(at.x + noise.gaussian(options.noise)));
        sample.y = static_cast<int>(std::lround(at.y + noise.gaussian(options.noise)));
        samples.push_back(sample);
    }
    if (options.flicker && !samples.empty()) {
        samples.back().validity = kTouchInvalidX;
        samples.back().x = 0;
    }
    for (int i = 0; i < options.after; ++i, ms += step)
        samples.push_back({ ms, false, 0, 0, 0, 0, 0 });
    return samples;
}

struct ReplayOptions {
    // How often the reader reads, and the spacing it gives each sample of a read.
    double readMs { 8 };
    double sampleMs { 1000.0 / 180 };
    TouchSettings settings;
};

struct Replay {
    std::vector<GamePadEvent> events;
    // Every touched sample as the ring had it, by serial.
    std::vector<TouchPoint> points;
    // The samples as fed, oldest first, for the true positions.
    std::vector<TraceSample> samples;
};

// Times are in µs as the feed's ticks: 1000 a ms.
constexpr double kReplayTicksPerMs = 1000;

// samples read every readMs, each read handing the feed what came since the last, newest first, the
// way VPAD's tight mode does.
inline Replay replay(const std::vector<TraceSample>& samples, const ReplayOptions& options)
{
    Replay out;
    out.samples = samples;
    GamePadFeed feed;
    feed.ticksPerMs = kReplayTicksPerMs;
    feed.spacing = static_cast<int64_t>(std::lround(options.sampleMs * kReplayTicksPerMs));
    feed.track.setSettings(options.settings);
    GamePadCounts counts;
    std::map<uint32_t, TouchPoint> points;
    size_t next = 0;
    double readAt = samples.empty() ? 0 : samples.front().ms + options.readMs / 2;
    while (next < samples.size()) {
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
        if (!read.empty()) {
            int64_t now = static_cast<int64_t>(std::lround(readAt * kReplayTicksPerMs));
            feedNewestFirst(feed, read.data(), static_cast<int>(read.size()), now, out.events, counts);
            TouchPoint ring[TouchTrack::kRingSize];
            int count = feed.track.recent(ring, TouchTrack::kRingSize);
            for (int i = 0; i < count; ++i)
                points[ring[i].serial] = ring[i];
        }
        readAt += options.readMs;
    }
    for (auto& [serial, point] : points)
        out.points.push_back(point);
    return out;
}

} // namespace Present
