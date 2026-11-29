// Biscotti::PassTiming: the window's counts, the longest pass and away time, the thresholds, and
// where a window starts and ends.

#include "PassTiming.h"

#include <cstdio>

namespace {

int failures = 0;

void expect(bool ok, const char* what)
{
    if (!ok) {
        fprintf(stderr, "pass-timing-test: FAIL %s\n", what);
        ++failures;
    }
}

void pass(Biscotti::PassTiming& timing, double start, double length)
{
    timing.begin(start);
    timing.end(start + length);
}

} // namespace

int main()
{
    Biscotti::PassTiming::Report report;

    {
        Biscotti::PassTiming timing;
        expect(!timing.take(50000, 10000, report), "nothing taken before a pass");
    }

    {
        Biscotti::PassTiming timing;
        pass(timing, 1000, 5);
        pass(timing, 1033, 5);
        pass(timing, 1100, 300);
        pass(timing, 1400, 1500);
        pass(timing, 3000, 10);
        expect(!timing.take(8000, 10000, report), "a window under its period stays open");
        expect(timing.take(11000, 10000, report), "a window over its period is taken");
        expect(report.passes == 5, "five passes counted");
        expect(report.busyMs == 1820, "busy time adds the passes up");
        expect(report.longestPassMs == 1500, "longest pass");
        expect(report.over250 == 2, "two passes over 250 ms");
        expect(report.overSecond == 1, "one pass over a second");
        expect(report.longestGapMs == 100, "longest away is the 100 ms before the last pass");
        expect(report.spanMs == 10000, "span runs from the first pass's start");
        expect(!timing.take(11000, 10000, report), "the next window starts empty");
    }

    {
        Biscotti::PassTiming timing;
        pass(timing, 0, 10);
        expect(timing.take(10000, 10000, report) && report.passes == 1, "one pass in its own window");
        timing.begin(10050);
        timing.end(10060);
        expect(!timing.take(15000, 10000, report), "the window after starts where the last was taken");
        expect(timing.take(20000, 10000, report) && report.passes == 1 && report.longestGapMs == 10050 - 10, "the gap across the edge counts in the next window");
    }

    if (failures) {
        fprintf(stderr, "pass-timing-test: %d failed\n", failures);
        return 1;
    }
    printf("pass-timing-test: ok\n");
    return 0;
}
