// Mac checks for the thread time tracker: the switch, the baseline pass, each core's share, threads
// that start and stop between passes, the named list and its order, and the line.
//   thread-times-test

#include "ThreadTimes.h"

#include <cstdio>
#include <cstring>
#include <map>
#include <string>

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

using Biscotti::ThreadSample;
using Biscotti::ThreadTimes;
using Biscotti::ThreadTimesReport;

Biscotti::ThreadTimesConfig configWith(const char* value)
{
    return Biscotti::ThreadTimesConfig::read([&](const char* name) -> const char* { return !strcmp(name, "WEBKIT_THREAD_TIMES") ? value : nullptr; });
}

constexpr uint64_t kSecond = 1000000000ull;

} // namespace

int main()
{
    check(configWith(nullptr).seconds == 0 && configWith("").seconds == 0, "off unless set");
    check(configWith("10").seconds == 10 && configWith("1").seconds == 1, "a number of seconds");
    check(configWith("often").seconds == 0 && configWith("-5").seconds == 0 && configWith("99999").seconds == 0, "anything else leaves it off");

    ThreadTimes tracker;
    ThreadTimesReport report;
    auto pass = [&](uint64_t at, std::initializer_list<ThreadSample> samples) {
        tracker.begin();
        for (auto& sample : samples)
            tracker.add(sample);
        return tracker.finish(at, report);
    };

    check(!pass(100 * kSecond, { { 1, "engine", 1, 5 * kSecond }, { 2, "net", 0, kSecond } }), "the first pass is only the baseline");
    check(report.threads == 2, "it still counts the threads");

    // Ten seconds later: the engine thread took 8.2 s of core 1, the network thread 1 s of core 0, a
    // thread allowed on any core 0.3 s, and one on core 2 took under the 2 percent floor.
    check(pass(110 * kSecond, { { 1, "engine", 1, 13200000000ull }, { 2, "net", 0, 2 * kSecond }, { 3, "worker", -1, 300000000ull },
              { 4, "writer", 2, 150000000ull } }),
        "the second pass reports");
    check(report.elapsedMs == 10000, "over 10000 ms");
    check(report.corePermille[1] == 820 && report.corePermille[0] == 100 && report.corePermille[2] == 15, "each core's share, in thousandths");
    check(report.anyPermille == 30, "threads on any core are their own share");
    check(report.threads == 4, "four threads read");
    check(report.topCount == 3, "the writer's 1.5 percent isn't named");
    check(!strcmp(report.top[0].name, "engine") && report.top[0].core == 1 && report.top[0].permille == 820, "the most is first");
    check(!strcmp(report.top[1].name, "net") && !strcmp(report.top[2].name, "worker") && report.top[2].core == -1, "then in order, with any core as -1");

    char line[512];
    Biscotti::formatThreadTimesLine(line, sizeof line, report);
    const char* expected = "threads: busy over 10000 ms: core 0 10.0%, core 1 82.0%, core 2 1.5%, any core 3.0%; 4 threads; most: \"engine\" core 1 82.0%, \"net\" core 0 10.0%, \"worker\" any 3.0%";
    check(!strcmp(line, expected), "the line");
    if (strcmp(line, expected))
        printf("    got %s\n", line);

    // The engine thread stops and a new one starts: only what each used since is counted, and the one
    // that's gone leaves its slot.
    check(pass(120 * kSecond, { { 2, "net", 0, 2500000000ull }, { 5, "fresh", 2, 400000000ull } }), "a third pass");
    check(report.corePermille[0] == 50 && report.corePermille[2] == 40 && report.corePermille[1] == 0, "a new thread counts what it has used, a stopped one nothing");
    check(report.topCount == 2 && !strcmp(report.top[0].name, "net") && !strcmp(report.top[1].name, "fresh"), "the order follows the shares");

    // A name that's missing or too long.
    check(pass(130 * kSecond, { { 6, nullptr, 1, 5 * kSecond }, { 7, "a very long thread name that doesn't fit its slot at all", 0, 4 * kSecond } }), "a fourth pass");
    check(!strcmp(report.top[0].name, "unnamed") && strlen(report.top[1].name) == 27, "a missing name is unnamed and a long one is cut");

    // A clock that didn't move reports nothing, and a counter that went backward counts as no time.
    check(!pass(130 * kSecond, { { 6, "x", 1, 0 } }), "no time passed, no report");
    check(pass(140 * kSecond, { { 6, "x", 1, 0 } }) && report.corePermille[1] == 0, "a counter that went back is no time");

    // More threads than there are slots: the extras are counted and left out.
    {
        ThreadTimes crowded;
        crowded.begin();
        for (uint32_t key = 1; key <= ThreadTimes::kMaxThreads + 10; ++key)
            crowded.add({ key, "t", 0, 0 });
        ThreadTimesReport crowdedReport;
        crowded.finish(kSecond, crowdedReport);
        check(crowdedReport.threads == ThreadTimes::kMaxThreads + 10, "every thread is counted");
    }

    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
