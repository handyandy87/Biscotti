// Mac checks for the audio under load, on a fake clock: a voice that plays a ring round and round as AX's
// does, a feed that keeps the ring as full as it can every 5 ms and stalls when told, and
// audio/RingGuard.h zeroing what played. Every frame written is a number of its own, so what the
// voice played shows a repeat, a gap or silence. Then FeedWatch's and FrameWatch's lines.
//   audio-load-test

#include "FeedWatch.h"
#include "audio/FrameWatch.h"
#include "audio/RingGuard.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <vector>

using namespace Media;
using Media::Audio::RingGuard;

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

constexpr uint32_t kRing = 16384;
// Frames in a millisecond at 48 kHz, and in a feed pass.
constexpr uint32_t kPerMs = 48;

// One channel of AudioOutput: the ring, a voice playing it at real time, and a feed.
struct Line {
    explicit Line(bool guarded)
        : guarded(guarded)
        , ring(kRing, 0)
    {
        guard.start(kRing);
    }

    // The voice moves a millisecond while it runs, and keeps what it played.
    void millisecond()
    {
        if (!running)
            return;
        for (uint32_t frame = 0; frame < kPerMs; ++frame)
            heard.push_back(ring[(played + frame) % kRing]);
        played += kPerMs;
    }

    // A feed pass: what AudioOutput::played() does, then a write up to the space, or up to most
    // frames queued when most isn't 0.
    void feed(uint32_t most = 0)
    {
        if (played > written)
            written = played;
        if (guarded) {
            int16_t* rings[] = { ring.data() };
            guard.zero(rings, 1, played, written);
        }
        uint64_t space = kRing - (written - played);
        if (most && written - played >= most)
            return;
        if (most)
            space = std::min<uint64_t>(space, most - (written - played));
        for (uint64_t frame = 0; frame < space; ++frame) {
            ring[(written + frame) % kRing] = static_cast<int16_t>(1 + next % 30000);
            ++next;
        }
        written += space;
    }

    // Runs ms milliseconds, with a feed pass every 5 when feeding.
    void run(uint32_t ms, bool feeding, uint32_t most = 0)
    {
        for (uint32_t at = 0; at < ms; ++at) {
            if (feeding && clock % 5 == 0)
                feed(most);
            millisecond();
            ++clock;
        }
    }

    bool guarded;
    RingGuard guard;
    std::vector<int16_t> ring;
    std::vector<int16_t> heard;
    uint64_t played { 0 };
    uint64_t written { 0 };
    uint64_t next { 0 };
    uint64_t clock { 0 };
    bool running { true };
};

// From heard[from], how many frames are silence and how many are out of place: anything but the
// number after the last one in order, which is what a repeat of an older lap is.
struct Heard {
    size_t silent { 0 };
    size_t repeated { 0 };
};

Heard listen(const Line& line, size_t from = 0)
{
    Heard result;
    int expect = 0;
    for (size_t index = 0; index < line.heard.size(); ++index) {
        int16_t sample = line.heard[index];
        bool next = !expect || sample == expect;
        if (index >= from && !sample)
            ++result.silent;
        else if (index >= from && !next)
            ++result.repeated;
        if (sample && next)
            expect = sample == 30000 ? 1 : sample + 1;
    }
    return result;
}

void steady()
{
    printf("a steady feed\n");
    for (bool guarded : { false, true }) {
        Line line(guarded);
        line.run(2000, true);
        Heard heard = listen(line);
        check(!heard.silent && !heard.repeated,
            guarded ? "with the guard every frame plays once, in order" : "without it the same");
    }
    Line line(true);
    line.run(2000, true);
    check(line.guard.total() > 0 && line.guard.total() <= line.played, "the guard zeroed only what played");
}

// The feed stops for stall ms with queued ms of audio in the ring, then comes back.
void stall(uint32_t queuedMs, uint32_t stallMs, bool guarded, Heard& during, Heard& after)
{
    Line line(guarded);
    line.run(1000, true, queuedMs * kPerMs);
    size_t from = line.heard.size();
    line.run(stallMs, false);
    during = listen(line, from);
    size_t back = line.heard.size();
    line.run(500, true, queuedMs * kPerMs);
    after = listen(line, back);
}

void stalls()
{
    printf("the feed stalls\n");
    Heard during, after;
    // 60 ms queued, as at the live edge, and a 200 ms stall.
    stall(60, 200, false, during, after);
    printf("        60 ms queued, 200 ms stall, no guard: %zu frames silent, %zu repeated\n", during.silent, during.repeated);
    check(during.repeated > 100 * kPerMs, "without the guard the voice plays the lap before once the queue runs out");
    stall(60, 200, true, during, after);
    printf("        60 ms queued, 200 ms stall, guard: %zu frames silent, %zu repeated\n", during.silent, during.repeated);
    check(during.repeated <= RingGuard::kLagFrames, "with it nothing older than the lag plays again");
    check(during.silent >= 139 * kPerMs, "and the rest of the stall is silence");
    check(!after.repeated, "and the feed carries on in order after");

    // A stall past the whole ring: whatever played in the last lap comes round again either way.
    stall(60, 500, true, during, after);
    printf("        60 ms queued, 500 ms stall, guard: %zu frames silent, %zu repeated\n", during.silent, during.repeated);
    check(during.repeated > 0, "a stall longer than the ring still repeats the last of it, the guard's limit");

    // The full ring the feed keeps when it can, and a stall shorter than it: no underrun at all.
    stall(0, 300, true, during, after);
    check(!during.silent && !during.repeated, "300 ms with a full ring of 341 ms plays on in order");
}

// HOME while the voice plays: with the release's stop the voice stops where it is, and nothing it
// played comes again; with the stop 2 s late, the way it was, the voice laps the full ring.
void release()
{
    printf("a release mid-playback\n");
    for (bool early : { true, false }) {
        Line line(true);
        line.run(1000, true);
        size_t from = line.heard.size();
        uint64_t stoppedAt = 0;
        if (early) {
            line.running = false;
            stoppedAt = line.played;
            // The feed stops while the foreground is away, and the release waits 2 s for the decoder.
            line.run(2100, false);
            check(line.played == stoppedAt, "the clock stands still while the voices are stopped");
        } else {
            line.run(2100, false);
            line.running = false;
        }
        Heard away = listen(line, from);
        if (early)
            check(line.heard.size() == from, "the early stop plays nothing after the release");
        else {
            printf("        stopped 2.1 s late: %zu frames repeated, %.1f laps of the ring\n", away.repeated,
                static_cast<double>(away.repeated) / kRing);
            check(away.repeated > 4 * kRing, "a stop that waits 2.1 s plays the ring over and over");
        }
        // The acquire: the voice starts from where it stopped, then the feed's first pass.
        line.running = true;
        size_t back = line.heard.size();
        line.run(1000, true);
        Heard after = listen(line, back);
        if (early)
            check(!after.repeated && !after.silent, "the acquire carries on from the next frame, in order");
    }
}

void feedWatch()
{
    printf("the feed watch\n");
    FeedWatch watch;
    double now = 10;
    for (int pass = 0; pass < 300; ++pass, now += 0.005)
        watch.pass(now, 0.3, 0);
    check(watch.take(now).empty(), "passes 5 ms apart say nothing");
    for (int pass = 0; pass < 100; ++pass, now += 0.005)
        watch.pass(now, 0.3, 0);
    now += 0.120;
    watch.pass(now, 0.18, 0);
    for (int pass = 0; pass < 200; ++pass, now += 0.005)
        watch.pass(now, 0.3, 0);
    std::string line = watch.take(now);
    printf("        %s\n", line.c_str());
    check(line.find("feed late by 125 ms") == 0, "a 125 ms gap is the worst");
    check(line.find("1 passes over 20 ms") != std::string::npos, "counted once");
    check(line.find("180 ms queued at the lowest") != std::string::npos, "with what was queued then");
    for (int pass = 0; pass < 300; ++pass, now += 0.005)
        watch.pass(now, 0.3, 3);
    line = watch.take(now);
    check(line.find("3 underruns") != std::string::npos, "underruns alone make a line");
    for (int pass = 0; pass < 300; ++pass, now += 0.005)
        watch.pass(now, 0.3, 3);
    check(watch.take(now).empty(), "and the same count again doesn't");
    watch.pause();
    now += 5;
    for (int pass = 0; pass < 300; ++pass, now += 0.005)
        watch.pass(now, 0.3, 3);
    check(watch.take(now).empty(), "time paused isn't late");
}

void frameWatch()
{
    printf("the AX frame watch\n");
    Audio::FrameWatch watch;
    uint32_t now = 4294000000u;
    for (int frame = 0; frame < 1000; ++frame, now += 3000)
        watch.frame(now, 3000, 1);
    auto report = watch.take();
    check(report.frames == 1000 && !report.late && report.worstMicros == 3000, "frames 3 ms apart, across the wrap, aren't late");
    now += 40000;
    for (int frame = 0; frame < 10; ++frame, now += 3000)
        watch.frame(now, 3000, 1);
    report = watch.take();
    check(report.late == 1 && report.worstMicros == 43000 && report.core == 1, "a 43 ms gap is one late frame, on core 1");
    for (int frame = 0; frame < 10; ++frame, now += 3000)
        watch.frame(now, 3000, 1);
    report = watch.take();
    check(!report.late && report.worstMicros == 3000, "and the next report starts over");

    // The 43 ms gap ended 60 ms before now: 103 ms back to 60 ms back.
    uint32_t gapEnd = now - 60000;
    auto gaps = watch.during(gapEnd - 50000, gapEnd - 40000);
    check(gaps.count == 1 && gaps.worstMicros == 43000, "a sound playing inside the gap sees it");
    gaps = watch.during(gapEnd + 1000, now);
    check(!gaps.count && !gaps.worstMicros, "a sound after it doesn't");
    gaps = watch.during(gapEnd - 60000, gapEnd - 44000);
    check(!gaps.count, "nor one that ended before it");
    for (uint32_t gap = 0; gap < Audio::FrameWatch::kGaps + 5; ++gap) {
        now += 10000;
        watch.frame(now, 3000, 1);
    }
    gaps = watch.during(gapEnd - 50000, now);
    check(gaps.count == Audio::FrameWatch::kGaps && gaps.worstMicros == 10000, "only the last 32 gaps are kept");
}

} // namespace

int main()
{
    steady();
    stalls();
    release();
    feedWatch();
    frameWatch();
    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
