// Runs a stylus trace through the GamePad's touch path on the Mac: the tight reader's timing,
// validity, settle, clamp, median, 1-euro filter and the lift speed. The trace is one of the Cemu
// gesture battery's finger paths with panel noise on top, or a recorded one.
//
// usage: gamepad-replay [options] --gesture NAME   every point and the lift speed
//        gamepad-replay [options] --all            a line a gesture, over --reps seeds
//        gamepad-replay [options] --trace FILE     a recorded trace, lines of ms,touched,validity,x,y
//        gamepad-replay --list                     the gestures
//
// options: --noise PX (4, the standard deviation), --seed N (1), --reps N (20), --phase MS (0),
//          --flicker (the last sample before the lift has X invalid), --read-ms MS (8),
//          --sample-ms MS (5.56). The GAMEPAD_ switches in the environment set the track as
//          env.txt does on the console.
//
// "old" is the speed Biscotti Web flung with before: the last delta of a 30 Hz loop that reads the
// newest sample, over the frames between its reads.

#include "TouchTraces.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

using namespace Present;

namespace {

struct Options {
    TraceOptions trace;
    ReplayOptions replay;
    int reps { 20 };
};

struct Result {
    TouchSpeed speed;
    bool lifted { false };
    // The old loop's speed in px a frame.
    double oldX { 0 };
    double oldY { 0 };
    // Mean distance from the true path, raw and filtered, and the filtered point's distance behind
    // the finger at the last touched sample.
    double rawError { 0 };
    double filteredError { 0 };
    double lag { 0 };
    // The filtered point's standard deviation over the second half of the touch, for a hold.
    double heldSpread { 0 };
    int points { 0 };
};

void oldLoopSpeed(const std::vector<TraceSample>& samples, double& x, double& y)
{
    constexpr double kLoopMs = 1000.0 / 30;
    x = y = 0;
    if (samples.empty())
        return;
    double loop = samples.front().ms;
    bool have = false;
    double lastX = 0, lastY = 0, lastMs = 0;
    size_t next = 0;
    while (next < samples.size()) {
        const TraceSample* newest = nullptr;
        while (next < samples.size() && samples[next].ms <= loop)
            newest = &samples[next++];
        if (newest) {
            if (!newest->touched || newest->validity)
                return;
            if (have) {
                double frames = std::max(1.0, (loop - lastMs) / kFrameMs);
                x = (newest->x - lastX) / frames;
                y = (newest->y - lastY) / frames;
            }
            have = true;
            lastX = newest->x;
            lastY = newest->y;
            lastMs = loop;
        }
        loop += kLoopMs;
    }
}

Result run(const std::vector<TraceSample>& samples, const Options& options, Replay* keep = nullptr)
{
    Result result;
    Replay replayed = replay(samples, options.replay);
    for (auto& event : replayed.events) {
        if (event.kind == GamePadEvent::Kind::TouchUp) {
            result.lifted = true;
            result.speed.x = event.speedX;
            result.speed.y = event.speedY;
        }
    }
    std::vector<const TraceSample*> touched;
    for (auto& sample : samples) {
        if (sample.touched)
            touched.push_back(&sample);
    }
    double meanX = 0, meanY = 0;
    std::vector<const TouchPoint*> held;
    const TouchPoint* last = nullptr;
    const TraceSample* lastTrue = nullptr;
    for (size_t i = 0; i < replayed.points.size() && i < touched.size(); ++i) {
        auto& point = replayed.points[i];
        if (point.dropped || !point.filtered)
            continue;
        auto& truth = *touched[i];
        result.rawError += std::hypot(point.rawX - truth.trueX, point.rawY - truth.trueY);
        result.filteredError += std::hypot(point.x - truth.trueX, point.y - truth.trueY);
        ++result.points;
        if (i >= touched.size() / 2) {
            held.push_back(&point);
            meanX += point.x;
            meanY += point.y;
        }
        last = &point;
        lastTrue = &truth;
    }
    if (result.points) {
        result.rawError /= result.points;
        result.filteredError /= result.points;
    }
    if (last)
        result.lag = std::hypot(last->x - lastTrue->trueX, last->y - lastTrue->trueY);
    if (!held.empty()) {
        meanX /= held.size();
        meanY /= held.size();
        for (auto* point : held)
            result.heldSpread += (point->x - meanX) * (point->x - meanX) + (point->y - meanY) * (point->y - meanY);
        result.heldSpread = std::sqrt(result.heldSpread / held.size());
    }
    oldLoopSpeed(samples, result.oldX, result.oldY);
    if (keep)
        *keep = std::move(replayed);
    return result;
}

void printSettings(const Options& options)
{
    auto& s = options.replay.settings;
    std::printf("# reads every %.2f ms, samples %.2f ms apart, noise %.1f px, settle %s, filter %s (mincutoff %.3f Hz, "
                "beta %.4f, dcutoff %.2f Hz), velocity over %.0f ms\n",
        options.replay.readMs, options.replay.sampleMs, options.trace.noise, s.settle ? "on" : "off", s.filter ? "on" : "off",
        s.minCutoff, s.beta, s.dCutoff, s.velocity.windowMs);
}

void printOne(const std::string& name, const std::vector<TraceSample>& samples, const Options& options, const PathPoint* finger)
{
    Replay replayed;
    Result result = run(samples, options, &replayed);
    printSettings(options);
    std::printf("# %s\n# sample_ms stamp_ms validity raw_x raw_y x y true_x true_y\n", name.c_str());
    std::vector<const TraceSample*> touched;
    for (auto& sample : samples) {
        if (sample.touched)
            touched.push_back(&sample);
    }
    for (size_t i = 0; i < replayed.points.size() && i < touched.size(); ++i) {
        auto& point = replayed.points[i];
        auto& truth = *touched[i];
        if (point.dropped || !point.filtered)
            std::printf("%8.2f %8.2f %u %4d %4d dropped %7.2f %7.2f\n", truth.ms, point.stamp / kReplayTicksPerMs, point.validity, point.rawX,
                point.rawY, truth.trueX, truth.trueY);
        else
            std::printf("%8.2f %8.2f %u %4d %4d %7.2f %7.2f %7.2f %7.2f\n", truth.ms, point.stamp / kReplayTicksPerMs, point.validity,
                point.rawX, point.rawY, point.x, point.y, truth.trueX, truth.trueY);
    }
    for (auto& event : replayed.events) {
        const char* kind = event.kind == GamePadEvent::Kind::TouchDown ? "down" : event.kind == GamePadEvent::Kind::TouchUp ? "up" : nullptr;
        if (kind)
            std::printf("# %s at %d,%d, %.2f ms\n", kind, event.x, event.y, event.time / kReplayTicksPerMs);
    }
    std::printf("# lift speed %.2f,%.2f px/frame (%.2f)", result.speed.x, result.speed.y, std::hypot(result.speed.x, result.speed.y));
    if (finger)
        std::printf(", finger %.2f,%.2f (%.2f)", finger->x, finger->y, std::hypot(finger->x, finger->y));
    std::printf(", old %.2f,%.2f (%.2f)\n", result.oldX, result.oldY, std::hypot(result.oldX, result.oldY));
    std::printf("# mean error raw %.2f px, filtered %.2f px; filtered %.2f px behind at the lift; spread over the second half %.2f px\n",
        result.rawError, result.filteredError, result.lag, result.heldSpread);
}

void printAll(const Options& options)
{
    printSettings(options);
    std::printf("# %d seeds a gesture, speeds in px/frame as mean (sd), errors in px as means\n", options.reps);
    std::printf("%-18s %7s %15s %15s %6s %6s %6s %6s\n", "gesture", "finger", "lift", "old", "raw", "filt", "lag", "spread");
    for (auto& gesture : batteryGestures()) {
        auto finger = pathLiftSpeed(gesture.path);
        double fingerSpeed = std::hypot(finger.x, finger.y);
        double sum = 0, squares = 0, oldSum = 0, oldSquares = 0, raw = 0, filtered = 0, lag = 0, spread = 0;
        for (int rep = 0; rep < options.reps; ++rep) {
            TraceOptions trace = options.trace;
            trace.seed = options.trace.seed + rep;
            trace.phaseMs = options.trace.phaseMs + rep * 0.37;
            Result result = run(sampleGesture(gesture.path, trace), options);
            // Signed along the finger's way, so a lift that goes backwards counts against it.
            double along = fingerSpeed > 0 ? (result.speed.x * finger.x + result.speed.y * finger.y) / fingerSpeed
                                            : std::hypot(result.speed.x, result.speed.y);
            double oldAlong = fingerSpeed > 0 ? (result.oldX * finger.x + result.oldY * finger.y) / fingerSpeed : std::hypot(result.oldX, result.oldY);
            sum += along;
            squares += along * along;
            oldSum += oldAlong;
            oldSquares += oldAlong * oldAlong;
            raw += result.rawError;
            filtered += result.filteredError;
            lag += result.lag;
            spread += result.heldSpread;
        }
        double n = options.reps;
        double mean = sum / n, oldMean = oldSum / n;
        char lift[32], old[32];
        std::snprintf(lift, sizeof(lift), "%.2f (%.2f)", mean, std::sqrt(std::max(0.0, squares / n - mean * mean)));
        std::snprintf(old, sizeof(old), "%.2f (%.2f)", oldMean, std::sqrt(std::max(0.0, oldSquares / n - oldMean * oldMean)));
        std::printf("%-18s %7.2f %15s %15s %6.2f %6.2f %6.2f %6.2f\n", gesture.name.c_str(), fingerSpeed, lift, old, raw / n, filtered / n,
            lag / n, spread / n);
    }
}

bool readTrace(const char* path, std::vector<TraceSample>& samples)
{
    std::ifstream file(path);
    if (!file)
        return false;
    std::string line;
    while (std::getline(file, line)) {
        if (line.empty() || line[0] == '#')
            continue;
        for (auto& c : line) {
            if (c == ',')
                c = ' ';
        }
        std::istringstream fields(line);
        TraceSample sample;
        int touched = 0, validity = 0;
        if (!(fields >> sample.ms >> touched >> validity >> sample.x >> sample.y))
            continue;
        sample.touched = touched;
        sample.validity = static_cast<uint16_t>(validity);
        sample.trueX = sample.x;
        sample.trueY = sample.y;
        samples.push_back(sample);
    }
    return true;
}

int usage()
{
    std::fprintf(stderr, "usage: gamepad-replay [--noise PX] [--seed N] [--reps N] [--phase MS] [--flicker] [--read-ms MS] "
                         "[--sample-ms MS] (--gesture NAME | --all | --trace FILE | --list)\n");
    return 2;
}

} // namespace

int main(int argc, char** argv)
{
    Options options;
    options.replay.settings = TouchSettings::fromEnvironment();
    const char* gesture = nullptr;
    const char* trace = nullptr;
    bool all = false;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        auto value = [&]() -> const char* { return i + 1 < argc ? argv[++i] : nullptr; };
        if (arg == "--gesture")
            gesture = value();
        else if (arg == "--trace")
            trace = value();
        else if (arg == "--all")
            all = true;
        else if (arg == "--flicker")
            options.trace.flicker = true;
        else if (arg == "--list") {
            for (auto& one : batteryGestures())
                std::printf("%s\n", one.name.c_str());
            return 0;
        } else if (arg == "--noise" || arg == "--seed" || arg == "--reps" || arg == "--phase" || arg == "--read-ms" || arg == "--sample-ms") {
            const char* text = value();
            if (!text)
                return usage();
            double number = std::atof(text);
            if (arg == "--noise")
                options.trace.noise = number;
            else if (arg == "--seed")
                options.trace.seed = static_cast<uint32_t>(number);
            else if (arg == "--reps")
                options.reps = std::max(1, static_cast<int>(number));
            else if (arg == "--phase")
                options.trace.phaseMs = number;
            else if (arg == "--read-ms")
                options.replay.readMs = number;
            else
                options.replay.sampleMs = number;
        } else
            return usage();
    }
    if (all) {
        printAll(options);
        return 0;
    }
    if (trace) {
        std::vector<TraceSample> samples;
        if (!readTrace(trace, samples)) {
            std::fprintf(stderr, "gamepad-replay: can't read %s\n", trace);
            return 1;
        }
        printOne(trace, samples, options, nullptr);
        return 0;
    }
    if (gesture) {
        for (auto& one : batteryGestures()) {
            if (one.name == gesture) {
                auto finger = pathLiftSpeed(one.path);
                printOne(one.name, sampleGesture(one.path, options.trace), options, &finger);
                return 0;
            }
        }
        std::fprintf(stderr, "gamepad-replay: no gesture %s, --list has them\n", gesture);
        return 1;
    }
    return usage();
}
