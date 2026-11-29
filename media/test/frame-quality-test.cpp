// FrameQuality's totals through a source's life: counts that grow, a backend that starts its counts
// over on a seek, dropped held under total, a new source, and the log pacing:
//
//   frame-quality-test
//
// Exits 1 on any failure.

#include "FrameQuality.h"

#include <cstdio>

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++failures;
    }
}

}

int main()
{
    Media::FrameQuality quality;
    check(quality.counts().total == 0 && quality.counts().dropped == 0, "starts at zero");

    quality.observe(100, 4);
    auto counts = quality.counts();
    check(counts.shown == 100 && counts.dropped == 4 && counts.total == 104, "total is shown plus dropped, dropped counted once");
    check(counts.corrupted == 0, "corrupted is 0");

    quality.observe(100, 4);
    check(quality.counts().total == 104 && quality.counts().dropped == 4, "the same counts change nothing");

    quality.observe(10, 1);
    counts = quality.counts();
    check(counts.shown == 110 && counts.dropped == 5 && counts.total == 115, "counts that start over carry on from the last");

    quality.observe(30, 1);
    counts = quality.counts();
    check(counts.shown == 130 && counts.dropped == 5 && counts.total == 135, "growth after a restart adds on");

    uint32_t last = quality.counts().total;
    for (uint32_t shown = 0; shown < 50; shown += 7) {
        quality.observe(shown, shown / 10);
        check(quality.counts().total >= last, "total never goes down");
        check(quality.counts().dropped <= quality.counts().total, "dropped never above total");
        last = quality.counts().total;
    }

    quality.reset();
    check(quality.counts().total == 0 && quality.counts().shown == 0 && quality.counts().dropped == 0, "reset clears a new source");
    quality.observe(0, 3);
    check(quality.counts().dropped == 3 && quality.counts().total == 3, "dropped alone still counts toward total");

    Media::FrameQuality pacing;
    check(!pacing.due(0, false), "no log while not playing");
    check(!pacing.due(1, true), "the first playing poll starts the interval");
    check(!pacing.due(10.9, true), "no log inside the interval");
    check(pacing.due(11, true), "a log once the interval has passed");
    check(!pacing.due(12, true), "the interval starts over after a log");
    check(!pacing.due(30, false), "a pause stops the log");
    check(!pacing.due(31, true), "and starts the interval over");
    check(pacing.due(41, true), "a log 10 s after");

    if (failures)
        return 1;
    std::printf("frame-quality-test: all passed\n");
    return 0;
}
