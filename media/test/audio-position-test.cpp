// What AudioPosition and the output do with position reads that can't be right, on the Mac:
//
//   audio-position-test
//
// A read with an offset at or past the end of the ring, or a loop count that goes back or jumps
// ahead, has to be counted and left out, and the reads after it have to carry on from the last
// good one instead of from the bad one. The output runs against the fake voices from fakes/, which
// can give one bad read on demand. Exits 1 on any failure.

#include "AudioOutput.h"
#include "AudioPosition.h"
#include "FakeAudio.h"

#include <chrono>
#include <cstdio>
#include <thread>

namespace {

unsigned failures = 0;

void check(bool ok, const char* what)
{
    if (!ok) {
        ++failures;
        printf("FAIL: %s\n", what);
    }
}

void positionChecks()
{
    constexpr uint32_t ring = 16384;
    Media::AudioPosition position;

    check(position.take(0, 100, ring) == 100, "a first read counts");
    check(position.take(3, 10, ring) == 3ull * ring + 10, "a later lap counts");
    check(position.take(3, 5, ring) == 3ull * ring + 10, "an offset a little back keeps the furthest");
    check(position.ignored() == 0, "none of those were left out");

    uint64_t good = position.played();
    check(position.take(3, ring, ring) == good, "an offset at the end of the ring is left out");
    check(position.take(3, ring + 7, ring) == good, "an offset past the end is left out");
    check(position.take(4000000000u, 5, ring) == good, "a huge loop count is left out");
    check(position.take(2, 5, ring) == good, "a loop count that went back is left out");
    check(position.ignored() == 4, "four reads were counted");
    check(position.lastIgnoredLaps() == 2 && position.lastIgnoredOffset() == 5, "the last one left out is kept for the log");

    check(position.take(3, 200, ring) == 3ull * ring + 200, "the read after a bad one carries on from the good one");
    check(position.take(3 + Media::AudioPosition::kMostLaps, 0, ring) == (3ull + Media::AudioPosition::kMostLaps) * ring,
        "the most laps ahead still counts");
    uint64_t far = position.played();
    check(position.take(3 + Media::AudioPosition::kMostLaps * 2 + 1, 0, ring) == far, "one lap past that is left out");

    position.restart();
    check(position.played() == 0 && position.ignored() == 5, "restart goes back to the top and keeps the count");
    check(position.take(0, 9, ring) == 9, "a restarted position counts from the top");
}

void outputChecks()
{
    Media::AudioOutput output;
    check(output.open(48000, 2), "the fake opens");
    check(output.unresampledOpens() == 1, "an output at AX's rate is counted");
    check(output.open(44100, 2), "the fake opens again");
    check(output.unresampledOpens() == 1, "an output at another rate is not");

    unsigned ignoredBefore = FakeAudio::ignoredReads();
    output.play();
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    uint64_t before = output.played();
    check(before > 0, "the voice moves");

    for (auto glitch : { FakeAudio::Glitch::OffsetPastEnd, FakeAudio::Glitch::LapsJump }) {
        unsigned ignored = output.ignoredReads();
        FakeAudio::glitch(glitch);
        uint64_t held = output.played();
        check(held >= before, "a bad read doesn't move the clock back");
        check(held < 16384, "a bad read doesn't move the clock far ahead");
        check(output.ignoredReads() == ignored + 1, "a bad read is counted");
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
        uint64_t after = output.played();
        check(after > held, "the clock moves on after a bad read");
        before = after;
    }
    check(FakeAudio::ignoredReads() == ignoredBefore + 2, "the fake counts both");
}

} // namespace

int main()
{
    positionChecks();
    outputChecks();
    if (failures) {
        printf("%u checks failed\n", failures);
        return 1;
    }
    printf("all checks passed\n");
    return 0;
}
