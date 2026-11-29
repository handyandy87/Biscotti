// Mac checks for AudioFeed.h's StuckWatch, OpenSettle and Wait, on a made-up clock: voices that
// never move get kAudioStuckRestarts restarts and then one give-up, and a scripted burst of seeks,
// each a new session that closes the output, opens it twice in all instead of at every seek. The
// wait between feed passes ends for room in the ring, for data from a producer that stalls and
// resumes, and at the backstop when nobody notifies.
//   audio-feed-test

#include "AudioFeed.h"

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace Media;
using Act = AudioFeed::StuckWatch::Act;

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

// Passes every 5 ms from start for seconds, restarting on Restart the way the players do. Each
// output, the first one too, plays for moves seconds and then stops where it is. The restarts and
// give-ups seen.
struct Run {
    unsigned restarts { 0 };
    unsigned giveUps { 0 };
    double gaveUpAt { -1 };
};

Run stuckFor(AudioFeed::StuckWatch& watch, double start, double seconds, double moves)
{
    Run run;
    double opened = start;
    for (double time = start; time < start + seconds; time += 0.005) {
        double playing = time - opened < moves ? time - opened : moves;
        Act act = watch.look(true, static_cast<uint64_t>(playing * 48000), time);
        if (act == Act::Restart) {
            ++run.restarts;
            watch.restart(time);
            opened = time;
        } else if (act == Act::GiveUp) {
            ++run.giveUps;
            run.gaveUpAt = time;
        }
    }
    return run;
}

void stuckWatch()
{
    printf("the stuck watch\n");
    AudioFeed::StuckWatch watch;
    Run run = stuckFor(watch, 0, 10, 0);
    printf("  %u restarts, gave up at %.2f s\n", run.restarts, run.gaveUpAt);
    check(run.restarts == PlayerTuning::kAudioStuckRestarts, "voices that never move get kAudioStuckRestarts restarts");
    check(run.giveUps == 1, "then one give-up");
    double expected = (PlayerTuning::kAudioStuckRestarts + 1) * PlayerTuning::kAudioStuck;
    check(run.gaveUpAt >= expected - 0.01 && run.gaveUpAt <= expected + 0.05, "about kAudioStuck apart each");
    check(watch.look(true, 0, 11) == Act::Wait, "and waits after it");

    watch.rearm(20);
    run = stuckFor(watch, 20, 1.2, 0);
    check(run.restarts == 2 && !run.giveUps, "a new session restarts again");

    // Voices that move a little after each restart and stop again keep getting restarts.
    AudioFeed::StuckWatch moving;
    run = stuckFor(moving, 0, 10, 0.05);
    printf("  moving between: %u restarts, %u give-ups\n", run.restarts, run.giveUps);
    check(run.restarts > PlayerTuning::kAudioStuckRestarts && !run.giveUps, "a move between restarts starts the count over");

    AudioFeed::StuckWatch idle;
    check(idle.look(false, 0, 0) == Act::Wait && idle.look(false, 0, 5) == Act::Wait, "nothing while not watching");
}

// The audio loop's open: a pass every 5 ms, a seek at each time in seeks closes the output, and
// it opens again once settle allows. Opens counted.
unsigned opensFor(const double* seeks, size_t count, double until, bool settled)
{
    AudioFeed::OpenSettle settle;
    bool open = false;
    unsigned opens = 0;
    size_t next = 0;
    for (double time = 0; time < until; time += 0.005) {
        while (next < count && seeks[next] <= time) {
            settle.changed(seeks[next]);
            open = false;
            ++next;
        }
        if (!open && (!settled || settle.mayOpen(time))) {
            open = true;
            ++opens;
        }
    }
    return opens;
}

void openSettle()
{
    printf("seek bursts\n");
    // A scrub: 29 seeks 7 ms apart, as the int42 run had.
    double scrub[29];
    for (unsigned index = 0; index < 29; ++index)
        scrub[index] = 1 + index * 0.007;
    unsigned before = opensFor(scrub, 29, 3, false);
    unsigned after = opensFor(scrub, 29, 3, true);
    printf("  29 seeks 7 ms apart: %u opens without the settle, %u with\n", before, after);
    check(before == 30, "without it the output opens at the start and again at every seek");
    check(after == 3, "with it at the start, at the first seek and once after the last");

    double lone[] = { 1, 2.5 };
    check(opensFor(lone, 2, 3, true) == 3, "lone seeks each open again");

    AudioFeed::OpenSettle settle;
    settle.changed(1);
    check(settle.mayOpen(1), "the first seek opens right away");
    settle.changed(1.1);
    check(!settle.mayOpen(1.2) && settle.mayOpen(1.101 + PlayerTuning::kSeekSettle), "a second close behind waits kSeekSettle");
    settle.changed(2);
    check(settle.mayOpen(2), "one after a quiet spell opens at once");
}

} // namespace

// The wait with frames in hand: till the voices have played enough for them, at least 1 ms and never
// past the backstop, which is also what it waits with nothing in hand or room already.
void waitTimes()
{
    printf("how long the feed waits\n");
    auto wait = [](bool playing, size_t pending, size_t space) { return AudioFeed::waitFor(playing, pending, space, 48000, 5, 20); };
    check(wait(false, 100, 0).ms == 20 && !wait(false, 100, 0).forRoom, "not playing waits the idle backstop");
    check(wait(true, 0, 0).ms == 5 && !wait(true, 0, 0).forRoom, "nothing in hand waits the backstop");
    check(wait(true, 1024, 0).ms == 5 && !wait(true, 1024, 0).forRoom, "a unit that needs 21 ms of room waits the backstop");
    check(wait(true, 100, 0).ms == 3 && wait(true, 100, 0).forRoom, "100 frames wait 3 ms for room");
    check(wait(true, 1024, 1000).ms == 1 && wait(true, 1024, 1000).forRoom, "24 frames short waits the 1 ms floor");
    check(wait(true, 10, 20).ms == 5 && !wait(true, 10, 20).forRoom, "room already there waits the backstop");
    check(AudioFeed::waitFor(true, 100, 0, 0, 5, 20).ms == 5, "no rate waits the backstop");
    check(AudioFeed::waitFor(true, 100, 0, 44100, 8, 20).ms == 3, "the rate counts: 100 frames at 44.1 kHz");
    AudioFeed::WaitCount count;
    char line[160];
    check(!count.take(line, sizeof(line)), "no waits, no line");
    count.ended(wait(true, 100, 0), false);
    count.ended(wait(true, 0, 0), true);
    check(count.take(line, sizeof(line)) && std::string(line).find("2 waits, 1 ended by data") != std::string::npos
            && std::string(line).find("1 for room") != std::string::npos,
        "the line counts waits, notifies and room waits");
    check(!count.take(line, sizeof(line)), "and starts over");
}

using Clock = std::chrono::steady_clock;

double since(Clock::time_point start)
{
    return std::chrono::duration<double>(Clock::now() - start).count();
}

// A feed that takes units the way the players' loop does, waiting with AudioFeed::waitFor between
// passes on a condition variable. The producer pushes one unit, goes quiet for 300 ms, and pushes
// another: with a notify the feed has each within a few ms though its backstop is 200 ms, with
// none it still has it inside the backstop, and the passes it makes while the producer is quiet
// stay about the backstop's count.
struct Stall {
    std::mutex lock;
    std::condition_variable changed;
    std::deque<double> units;
    std::vector<double> latencies;
    unsigned passes { 0 };
    bool quit { false };
};

std::vector<double> stalls(unsigned backstop, bool notify, unsigned& passes)
{
    Stall stall;
    auto start = Clock::now();
    std::thread feed([&] {
        std::unique_lock<std::mutex> locker(stall.lock);
        while (!stall.quit) {
            ++stall.passes;
            while (!stall.units.empty()) {
                stall.latencies.push_back(since(start) - stall.units.front());
                stall.units.pop_front();
            }
            auto wait = AudioFeed::waitFor(true, 0, 0, 48000, backstop, 20);
            stall.changed.wait_for(locker, std::chrono::milliseconds(wait.ms));
        }
    });
    for (int unit = 0; unit < 2; ++unit) {
        std::this_thread::sleep_for(std::chrono::milliseconds(unit ? 300 : 20));
        {
            std::lock_guard<std::mutex> locker(stall.lock);
            stall.units.push_back(since(start));
        }
        if (notify)
            stall.changed.notify_all();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    {
        std::lock_guard<std::mutex> locker(stall.lock);
        stall.quit = true;
    }
    stall.changed.notify_all();
    feed.join();
    passes = stall.passes;
    return stall.latencies;
}

void producerStalls()
{
    printf("a producer that stalls and resumes\n");
    unsigned passes = 0;
    auto latencies = stalls(200, true, passes);
    printf("  notified, backstop 200 ms: %zu taken, %.1f and %.1f ms late, %u passes\n", latencies.size(),
        latencies.size() > 0 ? latencies[0] * 1000 : -1.0, latencies.size() > 1 ? latencies[1] * 1000 : -1.0, passes);
    check(latencies.size() == 2 && latencies[0] < 0.02 && latencies[1] < 0.02, "a notify gets each unit taken at once, not at the backstop");
    check(passes <= 8, "and the quiet 300 ms costs a few passes, not 60");
    latencies = stalls(20, false, passes);
    printf("  not notified, backstop 20 ms: %zu taken, %.1f and %.1f ms late, %u passes\n", latencies.size(),
        latencies.size() > 0 ? latencies[0] * 1000 : -1.0, latencies.size() > 1 ? latencies[1] * 1000 : -1.0, passes);
    check(latencies.size() == 2 && latencies[0] < 0.08 && latencies[1] < 0.08, "with no notify the backstop still takes each within its wait");
}

int main()
{
    stuckWatch();
    openSettle();
    waitTimes();
    producerStalls();
    printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
