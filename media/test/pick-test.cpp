// Picks pictures at a TV's rate for two minutes of simulated playing, once the way the player used
// to, the latest one due by the audio clock as read, and once through Picker, and counts how the
// picks go:
//
//   pick-test
//
// The audio clock is the one StreamPlayer keeps: AX's position, which moves in 3 ms frames, read
// by the audio thread every 5 ms and run on from there by the wall clock. The screen's calls come a
// vsync apart with up to half a millisecond of lateness.
//
// Where the stream has more pictures than the TV has vsyncs, 60 fps on 59.94 Hz, some have to be
// dropped and none repeated; the other way round, some repeated and none dropped. Picker has to
// do just that, with no more than one extra, and never flip from one to the other within a second.
// The picture on screen may be at most a picture's time, less the half frame it goes up early, and
// 4 ms more off from the clock. 30 fps on 59.94 Hz repeats every other vsync. Exits 1 on any
// failure.

#include "Picker.h"

#include <cmath>
#include <cstdio>
#include <deque>
#include <random>

namespace {

constexpr double kSeconds = 120;
constexpr double kAxFrame = 0.003;
constexpr double kAudioThreadPeriod = 0.005;
constexpr double kLateness = 0.0005;
constexpr double kNaiveLead = 0.008;

struct Counts {
    unsigned drops { 0 };
    unsigned repeats { 0 };
    // A drop within a second of a repeat, or a repeat within a second of a drop.
    unsigned flips { 0 };
    double worstOff { 0 };
};

Counts run(bool picker, double pictureRate, double vsyncRate, unsigned seed)
{
    std::mt19937 random(seed);
    std::uniform_real_distribution<double> lateness(0, kLateness);
    std::uniform_real_distribution<double> phase(0, kAudioThreadPeriod);
    Media::Picker pick;
    Counts counts;
    // Pictures decoded and waiting, by number, the next one after the last in the queue.
    std::deque<long> waiting;
    long next = 0;
    long shown = -1;
    double lastRepeat = -10;
    double lastDrop = -10;
    for (long vsync = 0; vsync < static_cast<long>(kSeconds * vsyncRate); ++vsync) {
        double wall = vsync / vsyncRate + lateness(random);
        // The media plays at the wall clock's rate. The audio thread last read AX somewhere in the
        // last period, and AX's position had only moved in whole frames by then.
        double readAt = wall - phase(random);
        double audio = std::floor(readAt / kAxFrame) * kAxFrame + (wall - readAt);
        // The decoder keeps a few pictures ahead.
        while (waiting.size() < 4)
            waiting.push_back(next++);
        size_t take;
        if (picker)
            take = pick.pick(waiting.size(), [&](size_t index) { return waiting[index] / pictureRate; }, audio, true, shown >= 0, wall);
        else {
            take = 0;
            while (take < waiting.size() && waiting[take] / pictureRate <= audio + kNaiveLead)
                ++take;
            if (shown < 0 && !take)
                take = 1;
        }
        if (shown >= 0 && take > 1) {
            counts.drops += take - 1;
            counts.flips += wall - lastRepeat < 1;
            lastDrop = wall;
        } else if (shown >= 0 && !take) {
            ++counts.repeats;
            counts.flips += wall - lastDrop < 1;
            lastRepeat = wall;
        }
        for (size_t index = 0; index < take; ++index) {
            shown = waiting.front();
            waiting.pop_front();
        }
        if (vsync > vsyncRate)
            counts.worstOff = std::fmax(counts.worstOff, std::fabs(shown / pictureRate - wall));
    }
    return counts;
}

} // namespace

int main()
{
    int failures = 0;
    struct Case {
        double pictureRate;
        double vsyncRate;
    };
    for (const Case& rates : { Case { 60, 59.94 }, Case { 59.94, 60 }, Case { 30, 59.94 } }) {
        double needed = (rates.pictureRate > rates.vsyncRate ? rates.pictureRate - rates.vsyncRate : 0) * kSeconds;
        printf("  %.2f fps on %.2f Hz, %.1f to drop:\n", rates.pictureRate, rates.vsyncRate, needed);
        for (unsigned seed : { 1u, 2u, 3u }) {
            Counts naive = run(false, rates.pictureRate, rates.vsyncRate, seed);
            Counts picked = run(true, rates.pictureRate, rates.vsyncRate, seed);
            printf("    seed %u: as read, %u dropped, %u repeated, %u flips, %.1f ms off at worst;"
                " Picker, %u dropped, %u repeated, %u flips, %.1f ms off at worst\n",
                seed, naive.drops, naive.repeats, naive.flips, naive.worstOff * 1000, picked.drops, picked.repeats, picked.flips,
                picked.worstOff * 1000);
            bool ok = !picked.flips && picked.worstOff < 1 / rates.pictureRate - kNaiveLead + 0.004;
            if (rates.pictureRate > rates.vsyncRate)
                ok = ok && !picked.repeats && picked.drops <= needed + 1;
            else
                ok = ok && !picked.drops && picked.repeats <= (rates.vsyncRate - rates.pictureRate) * kSeconds + 1;
            printf("    %s Picker drops or repeats only what it has to, once each\n", ok ? "ok  " : "FAIL");
            failures += !ok;
        }
    }
    printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
