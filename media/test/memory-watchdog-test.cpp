// Mac checks for the memory watchdog's policy: the env.txt switches, the levels and their margin, the
// 30 s spacing and the trend line, with readings made up in place of malloc's. Then the memory
// guard's: its switches, its line, its stops, a page that allocates until it's stopped, and two
// Octane runs from the console that it has to leave alone.
//   memory-watchdog-test

#include "MemoryWatchdog.h"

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

using Biscotti::MemoryLevel;
using Biscotti::MemoryWatchdogConfig;
using Biscotti::MemoryWatchdogPolicy;

MemoryWatchdogConfig configWith(std::map<std::string, std::string> env)
{
    return MemoryWatchdogConfig::read([&](const char* name) -> const char* {
        auto found = env.find(name);
        return found == env.end() ? nullptr : found->second.c_str();
    });
}

uint64_t mib(double value)
{
    return static_cast<uint64_t>(value * Biscotti::kMiB);
}

using Biscotti::MemoryGuardConfig;
using Biscotti::MemoryGuardPolicy;
using Biscotti::MemoryStop;

MemoryGuardConfig guardWith(std::map<std::string, std::string> env)
{
    return MemoryGuardConfig::read([&](const char* name) -> const char* {
        auto found = env.find(name);
        return found == env.end() ? nullptr : found->second.c_str();
    });
}

// malloc's sbrk block on the console with webtest: in use plus MEM2 free in every `memory:` line.
constexpr double kHeapMiB = 874.5;

// `memory: in use` every 5 s from webtest on the console, Octane with the block pool on, both runs
// to the end with TypeScript passing: 18:00:26-18:04:23 and 19:08:27-19:12:57 on 2026-10-03.
const double kOctaneRun1[] = { 28.4, 130.0, 159.4, 160.0, 186.7, 212.1, 221.3, 227.4, 229.1, 229.4, 229.4, 224.9, 256.3, 269.3, 388.3,
    433.8, 423.6, 451.8, 439.0, 453.5, 580.2, 581.3, 581.9, 582.9, 583.8, 581.2, 580.4, 584.6, 583.4, 583.8,
    585.4, 617.1, 629.5, 637.8, 683.7, 710.9, 721.1, 718.3, 702.7, 702.7, 702.7, 702.7, 702.7, 702.7, 702.7,
    702.7, 702.7, 702.7 };
const double kOctaneRun2[] = { 28.4, 129.9, 159.4, 160.2, 186.8, 212.1, 228.6, 230.3, 248.3, 245.9, 290.3, 380.7, 407.1, 406.5, 440.2,
    465.8, 567.8, 568.3, 569.0, 570.3, 571.1, 571.7, 566.5, 567.5, 571.6, 572.1, 573.7, 593.4, 642.7, 652.8,
    673.5, 731.0, 742.0, 745.6, 731.3, 725.6, 725.6, 725.6, 725.6, 725.6, 725.6, 725.6, 725.6, 725.6, 725.6,
    725.6, 725.6, 725.6, 725.6, 725.6, 725.6, 725.6, 725.6, 725.6, 725.6 };

// Replays a 5 s trace the way the guard's thread sees it, every 100 ms, straight lines between
// samples. The number of stops, and the highest reading.
template<size_t n> int replay(const double (&trace)[n], double& peak)
{
    MemoryGuardPolicy policy(MemoryGuardConfig().line(mib(kHeapMiB)), 0);
    int stops = 0;
    peak = 0;
    for (size_t i = 0; i + 1 < n; i++) {
        for (int step = 0; step < 50; step++) {
            double value = trace[i] + (trace[i + 1] - trace[i]) * step / 50;
            if (value > peak)
                peak = value;
            if (policy.check(mib(value), 0, i * 5 + step * 0.1) != MemoryStop::None)
                ++stops;
        }
    }
    return stops;
}

// A page that allocates at rate MiB/s from 100 MiB in a heap of kHeapMiB with a 16 MiB reserve, and
// a burst of burst MiB at once when it gets to burstAt. The guard checks every 100 ms, and the script
// takes the stop 10 ms later, at a loop's trap check. The highest in use and how the guard stopped it.
struct Run {
    double peak;
    MemoryStop why;
    bool aborted;
};

Run allocate(double rate, double burstAt = 0, double burst = 0)
{
    MemoryGuardConfig config;
    MemoryGuardPolicy policy(config.line(mib(kHeapMiB)), 0);
    double used = 100, reserve = config.reserveMiB;
    uint64_t releases = 0;
    bool burstDone = false;
    for (int tick = 0; tick < 100000; tick++) {
        double want = rate / 10;
        if (!burstDone && burstAt && used + want >= burstAt) {
            want += burst;
            burstDone = true;
        }
        if (used + want > kHeapMiB - reserve) {
            if (!reserve || used + want > kHeapMiB)
                return { used, MemoryStop::None, true };
            reserve = 0;
            ++releases;
        }
        used += want;
        MemoryStop why = policy.check(mib(used), releases, tick * 0.1);
        if (why != MemoryStop::None) {
            double last = used + rate / 100;
            if (last > kHeapMiB - reserve) {
                if (!reserve || last > kHeapMiB)
                    return { used, why, true };
                reserve = 0;
            }
            return { last, why, false };
        }
    }
    return { used, MemoryStop::None, false };
}

}

int main()
{
    MemoryWatchdogConfig defaults = configWith({ });
    check(defaults.budgetMiB == 600 && defaults.softMiB == 360 && defaults.hardMiB == 510, "defaults: 600 MiB budget, soft at 360, hard at 510");
    check(defaults.logSeconds == 10 && !defaults.pressure, "defaults: a line every 10 s, no releases");
    auto absent = [](const char*) -> const char* { return nullptr; };
    check(MemoryWatchdogConfig::read(absent, false).logSeconds == 0, "memory lines default off below debug");
    auto interval = [](const char* name) -> const char* { return !strcmp(name, "WEBKIT_MEMORY_LOG_S") ? "7" : nullptr; };
    check(MemoryWatchdogConfig::read(interval, false).logSeconds == 7, "explicit memory interval wins below debug");
    auto noInterval = [](const char* name) -> const char* { return !strcmp(name, "WEBKIT_MEMORY_LOG_S") ? "0" : nullptr; };
    check(MemoryWatchdogConfig::read(noInterval, true).logSeconds == 0, "explicit memory interval off wins at debug");
    check(!Biscotti::CollectionLogConfig::read(absent, false).logs(0xffffffffu), "GC lines default off below debug");
    auto everyGC = [](const char* name) -> const char* { return !strcmp(name, "WEBKIT_GC_LOG_MS") ? "0" : nullptr; };
    check(Biscotti::CollectionLogConfig::read(everyGC, false).logs(0), "explicit GC interval wins below debug");
    auto noGC = [](const char* name) -> const char* { return !strcmp(name, "WEBKIT_GC_LOG_MS") ? "99999999" : nullptr; };
    check(!Biscotti::CollectionLogConfig::read(noGC, true).logs(1000), "explicit GC suppression wins at debug");
    check(!Biscotti::MemoryBreakdownConfig::read(absent, false).events, "memory breakdown defaults off below debug");
    auto allKinds = [](const char* name) -> const char* { return !strcmp(name, "WEBKIT_MEMORY_BREAKDOWN") ? "1" : nullptr; };
    auto kinds = Biscotti::MemoryBreakdownConfig::read(allKinds, false);
    check(kinds.events && kinds.periodic, "explicit breakdown on wins below debug");
    auto noKinds = [](const char* name) -> const char* { return !strcmp(name, "WEBKIT_MEMORY_BREAKDOWN") ? "0" : nullptr; };
    check(!Biscotti::MemoryBreakdownConfig::read(noKinds, true).events, "explicit breakdown off wins at debug");

    MemoryWatchdogConfig low = configWith({ { "WEBKIT_MEMORY_BUDGET_MIB", "120" }, { "WEBKIT_MEMORY_PRESSURE", "1" } });
    check(low.softMiB == 72 && low.hardMiB == 102 && low.pressure, "a 120 MiB budget puts the lines at 72 and 102");
    MemoryWatchdogConfig lines = configWith({ { "WEBKIT_MEMORY_SOFT_MIB", "200" }, { "WEBKIT_MEMORY_HARD_MIB", "300" }, { "WEBKIT_MEMORY_LOG_S", "0" } });
    check(lines.softMiB == 200 && lines.hardMiB == 300 && lines.logSeconds == 0, "soft, hard and the log interval each take their own switch");
    MemoryWatchdogConfig crossed = configWith({ { "WEBKIT_MEMORY_SOFT_MIB", "300" }, { "WEBKIT_MEMORY_HARD_MIB", "100" } });
    check(crossed.hardMiB == 300, "a hard line under the soft one moves up to it");
    MemoryWatchdogConfig junk = configWith({ { "WEBKIT_MEMORY_BUDGET_MIB", "lots" }, { "WEBKIT_MEMORY_LOG_S", "5s" }, { "WEBKIT_MEMORY_PRESSURE", "yes" } });
    check(junk.budgetMiB == 600 && junk.logSeconds == 10 && !junk.pressure, "values that aren't whole numbers, and pressure other than 1, keep the defaults");
    check(!defaults.survey && configWith({ { "MEMORY_STATS_WALK", "1" } }).survey && !configWith({ { "MEMORY_STATS_WALK", "11" } }).survey,
        "the heap survey is off unless MEMORY_STATS_WALK is exactly 1");
    check(!configWith({ { "WEBKIT_MEMORY_PRESSURE", "10" } }).pressure && !configWith({ { "WEBKIT_MEMORY_PRESSURE", "" } }).pressure, "pressure is on for exactly 1");

    {
        // Budget 100 MiB: soft 60, hard 85, margin 2 MiB.
        MemoryWatchdogPolicy policy(configWith({ { "WEBKIT_MEMORY_BUDGET_MIB", "100" } }));
        check(policy.check(mib(59), 0) == MemoryLevel::None && policy.level() == MemoryLevel::None, "under the soft line: nothing");
        check(policy.check(mib(60), 1) == MemoryLevel::Soft, "at the soft line: a soft release");
        check(policy.check(mib(70), 2) == MemoryLevel::None && policy.level() == MemoryLevel::Soft, "still over it 1 s later: nothing, the level stays");
        check(policy.check(mib(70), 30.9) == MemoryLevel::None, "29.9 s later: still nothing");
        check(policy.check(mib(70), 31) == MemoryLevel::Soft, "30 s later and still over: soft again");
        check(policy.check(mib(58.5), 32) == MemoryLevel::None && policy.level() == MemoryLevel::Soft, "inside the 2 MiB margin under the line the level stays");
        check(policy.check(mib(57.5), 33) == MemoryLevel::None && policy.level() == MemoryLevel::None, "below the margin the level goes");
        check(policy.check(mib(61), 40) == MemoryLevel::None && policy.level() == MemoryLevel::Soft, "back over within 30 s of the last release: the level, no release");
        check(policy.check(mib(61), 61) == MemoryLevel::Soft, "and the release once the 30 s are up");
        check(policy.check(mib(85), 62) == MemoryLevel::Hard, "a hard release doesn't wait on a soft one");
        check(policy.check(mib(70), 70) == MemoryLevel::None && policy.level() == MemoryLevel::Soft, "under the hard line by more than the margin: soft level, but no soft release within 30 s of a hard one");
        check(policy.check(mib(70), 92) == MemoryLevel::Soft, "soft again 30 s after the hard one");
        check(policy.check(mib(90), 93) == MemoryLevel::Hard, "a second hard release 31 s after the first");
        check(policy.check(mib(84), 94) == MemoryLevel::None && policy.level() == MemoryLevel::Hard, "the hard level keeps inside its margin");
        check(policy.check(mib(90), 123) == MemoryLevel::Hard, "and repeats every 30 s while over");
    }
    {
        MemoryWatchdogPolicy policy(configWith({ { "WEBKIT_MEMORY_BUDGET_MIB", "100" } }));
        check(policy.check(mib(95), 0) == MemoryLevel::Hard, "straight from nothing past the hard line: hard, not soft");
        check(policy.check(mib(10), 1) == MemoryLevel::None && policy.level() == MemoryLevel::None, "and all the way down clears it");
    }
    {
        // A 20 MiB budget still gets a 1 MiB margin.
        MemoryWatchdogPolicy policy(configWith({ { "WEBKIT_MEMORY_BUDGET_MIB", "20" } }));
        policy.check(mib(12), 0);
        check(policy.check(mib(11.2), 1) == MemoryLevel::None && policy.level() == MemoryLevel::Soft, "small budgets keep a 1 MiB margin");
        check(policy.hardLine() == mib(17), "the hard line in bytes");
    }
    {
        MemoryWatchdogPolicy policy(defaults);
        check(policy.logDue(5), "the first check logs");
        check(!policy.logDue(14.9), "not again before 10 s");
        check(policy.logDue(15), "again at 10 s");
        MemoryWatchdogPolicy quiet(lines);
        check(!quiet.logDue(0) && !quiet.logDue(100), "WEBKIT_MEMORY_LOG_S=0 never logs");
    }
    {
        Biscotti::MemoryReading reading { static_cast<uint32_t>(mib(212.44)), static_cast<uint32_t>(mib(700.06)), static_cast<uint32_t>(mib(40)), 12,
            static_cast<uint32_t>(mib(230.96)), 1, 0, static_cast<uint32_t>(mib(18.5)), 35 };
        char line[256];
        Biscotti::formatMemoryLine(line, sizeof line, reading);
        const char* expected = "memory: in use 212.4 MiB, MEM2 free 700.1 MiB, JS heap 40.0 MiB, collections 12, peak 231.0 MiB, soft 1, hard 0, last freed 18.5 MiB, check 35 us";
        check(!strcmp(line, expected), "the trend line");
        if (strcmp(line, expected))
            printf("    got %s\n", line);
        Biscotti::MemoryReading top { 0xffffffffu, 0, 0, 0, 0xffffffffu, 0, 0, 0, 0 };
        Biscotti::formatMemoryLine(line, sizeof line, top);
        check(!strncmp(line, "memory: in use 4096.0 MiB", 25), "4 GiB less a byte doesn't overflow the tenths");
    }

    {
        Biscotti::HeapReading heap { static_cast<uint32_t>(mib(874)), 196608, 15430, static_cast<uint32_t>(mib(241.04)), static_cast<uint32_t>(mib(240.5)),
            16368, 15429, 0, 0 };
        char line[256];
        Biscotti::formatHeapLine(line, sizeof line, heap);
        const char* expected = "memory: heap arena 874.0 MiB, top 192 KiB, free 241.0 MiB in 15430 chunks, under 32 KiB 240.5 MiB, 15-17 KiB holes 15429, largest 15 KiB, pool 0 slabs 0 blocks free";
        check(!strcmp(line, expected), "the heap line");
        if (strcmp(line, expected))
            printf("    got %s\n", line);
    }

    {
        MemoryGuardConfig guard = guardWith({ });
        check(guard.on && guard.headroomMiB == 48 && guard.reserveMiB == 16, "guard defaults: on, line 48 MiB under the heap's end, 16 MiB reserve");
        check(!guardWith({ { "WEBKIT_MEMORY_GUARD", "0" } }).on && guardWith({ { "WEBKIT_MEMORY_GUARD", "1" } }).on && guardWith({ { "WEBKIT_MEMORY_GUARD", "00" } }).on,
            "WEBKIT_MEMORY_GUARD=0 and only 0 turns it off");
        MemoryGuardConfig set = guardWith({ { "WEBKIT_MEMORY_GUARD_MIB", "64" }, { "WEBKIT_MEMORY_RESERVE_MIB", "0" } });
        check(set.headroomMiB == 64 && set.reserveMiB == 0, "the headroom and the reserve take their own switches");
        check(guardWith({ { "WEBKIT_MEMORY_GUARD_MIB", "48 MiB" } }).headroomMiB == 48, "a headroom that isn't a whole number keeps 48");
        check(guard.line(mib(kHeapMiB)) == mib(826.5), "the line for the console's 874.5 MiB heap is 826.5 MiB");
        check(guard.line(mib(40)) == 0, "a heap smaller than the headroom gets no line");
    }
    {
        MemoryGuardPolicy policy(mib(800), 0);
        check(policy.check(mib(799), 0, 0) == MemoryStop::None && policy.armed(), "under the line: nothing");
        check(policy.check(mib(800), 0, 0.1) == MemoryStop::Line && !policy.armed(), "at the line: a stop");
        check(policy.check(mib(810), 0, 0.2) == MemoryStop::None, "still over 100 ms later, not handled: nothing yet");
        check(policy.check(mib(810), 0, 1.1) == MemoryStop::Line, "a second later and not handled: stops again");
        policy.handled();
        check(policy.check(mib(810), 0, 5) == MemoryStop::None, "handled and still over: no more stops");
        check(policy.check(mib(790), 0, 6) == MemoryStop::None && !policy.armed(), "under the line but inside the 16 MiB margin: not armed");
        check(policy.check(mib(783), 0, 7) == MemoryStop::None && policy.armed(), "16 MiB under: armed");
        check(policy.check(mib(801), 0, 8) == MemoryStop::Line, "and the line stops it again");
        policy.handled();
        check(policy.check(mib(805), 1, 8.1) == MemoryStop::Reserve, "a reserve release stops it while it holds over the line");
        check(policy.check(mib(805), 1, 8.2) == MemoryStop::None, "the same release once");
        check(policy.check(mib(300), 2, 9) == MemoryStop::Reserve, "and well under the line");
        policy.handled();
        policy.handled();
        check(policy.check(mib(300), 2, 10) == MemoryStop::None && policy.armed(), "handled twice is the same as once");
    }
    {
        MemoryGuardPolicy started(mib(800), 3);
        check(started.check(mib(10), 3, 0) == MemoryStop::None, "releases from before the guard started don't stop anything");
        MemoryGuardPolicy never(0, 0);
        check(never.check(mib(4000), 0, 0) == MemoryStop::None && never.check(mib(10), 1, 1) == MemoryStop::Reserve, "no line: only the reserve stops it");
    }
    {
        double peak = 0;
        int stops = replay(kOctaneRun1, peak);
        printf("    Octane run 1: peak %.1f MiB, %.1f MiB under the line, %d stops\n", peak, 826.5 - peak, stops);
        check(!stops && peak > 700, "Octane run 1 (peak 721.1 MiB) never stops");
        stops = replay(kOctaneRun2, peak);
        printf("    Octane run 2: peak %.1f MiB, %.1f MiB under the line, %d stops\n", peak, 826.5 - peak, stops);
        check(!stops && peak > 740, "Octane run 2 (peak 745.6 MiB) never stops");
    }
    {
        // 25 MiB/s is the fastest climb in the Octane runs (126.7 MiB in one 5 s step).
        for (double rate : { 5.0, 25.0, 100.0, 250.0 }) {
            Run run = allocate(rate);
            printf("    %.0f MiB/s: stopped at %.1f MiB by the %s, %.1f MiB to the heap's end%s\n", rate, run.peak,
                run.why == MemoryStop::Line ? "line" : run.why == MemoryStop::Reserve ? "reserve" : "nothing", kHeapMiB - run.peak, run.aborted ? ", failed" : "");
            check(!run.aborted && run.why == MemoryStop::Line, "a page climbing steadily is stopped at the line, the reserve untouched");
        }
        Run burst = allocate(25, 820, 40);
        printf("    a 40 MiB burst at 820 MiB: stopped at %.1f MiB by the %s\n", burst.peak, burst.why == MemoryStop::Reserve ? "reserve" : "line");
        check(!burst.aborted && burst.why != MemoryStop::None, "a burst past the line is stopped");
        Run past = allocate(25, 800, 60);
        check(!past.aborted && past.why == MemoryStop::Reserve, "a burst that needs the reserve is stopped by its release");
        Run over = allocate(25, 600, 400);
        check(over.aborted, "one request bigger than everything left still fails, as it would without the guard");
    }

    // The gc: line and which collections get one.
    {
        check(configWith({}).logSeconds == 10 && Biscotti::CollectionLogConfig::read([](const char*) -> const char* { return nullptr; }).minMs == 20,
            "gc: lines default to collections of 20 ms or more");
        auto gc = [](const char* value) {
            return Biscotti::CollectionLogConfig::read([&](const char* name) -> const char* { return !strcmp(name, "WEBKIT_GC_LOG_MS") ? value : nullptr; });
        };
        check(gc("0").logs(0) && gc("0").logs(5), "WEBKIT_GC_LOG_MS=0 logs every collection");
        check(!gc("50").logs(49) && gc("50").logs(50) && gc("50").logs(900), "WEBKIT_GC_LOG_MS=50 logs from 50 ms");
        check(!gc("99999999").logs(1125), "a number past what a page can take turns the lines off");
        check(gc("slow").minMs == 20 && gc("").minMs == 20 && gc("-3").minMs == 20, "a value that isn't a whole number keeps 20");
        Biscotti::CollectionReading full { true, 1125, static_cast<uint32_t>(mib(190.04)), static_cast<uint32_t>(mib(40.0)), static_cast<uint32_t>(mib(412.3)), 12, 1480 };
        char line[192];
        Biscotti::formatCollectionLine(line, sizeof line, full);
        const char* expected = "gc: full collection took 1125 ms, JS heap 190.0 -> 40.0 MiB, malloc 412.3 MiB, collection 12, 1480 ms in all";
        check(!strcmp(line, expected), "the gc: line");
        if (strcmp(line, expected))
            printf("    got %s\n", line);
        Biscotti::CollectionReading eden { false, 31, 0, 0, 0, 1, 31 };
        Biscotti::formatCollectionLine(line, sizeof line, eden);
        check(!strncmp(line, "gc: eden collection took 31 ms, JS heap 0.0 -> 0.0 MiB", 54), "an eden collection says eden");
    }

    // The by-kind line's schedule.
    {
        using Biscotti::BreakdownWhy;
        auto breakdown = [](const char* value) {
            return Biscotti::MemoryBreakdownConfig::read([&](const char* name) -> const char* { return !strcmp(name, "WEBKIT_MEMORY_BREAKDOWN") ? value : nullptr; });
        };
        check(breakdown(nullptr).events && !breakdown(nullptr).periodic, "by-kind lines are on at events by default, with no periodic one");
        check(breakdown("1").events && breakdown("1").periodic, "WEBKIT_MEMORY_BREAKDOWN=1 adds the periodic line");
        check(!breakdown("0").events && !breakdown("0").periodic, "WEBKIT_MEMORY_BREAKDOWN=0 turns them off");
        check(breakdown("yes").events && !breakdown("yes").periodic, "another value keeps the default");

        Biscotti::BreakdownSchedule events(breakdown(nullptr), 10);
        check(events.next(100, BreakdownWhy::None) == BreakdownWhy::None, "nothing at the first frame");
        check(events.next(102.9, BreakdownWhy::None) == BreakdownWhy::None, "nothing before 3 s");
        check(events.next(103, BreakdownWhy::None) == BreakdownWhy::Start, "the start line at 3 s");
        check(events.next(104, BreakdownWhy::None) == BreakdownWhy::None && events.next(500, BreakdownWhy::None) == BreakdownWhy::None,
            "the start line once, and no periodic one by default");
        check(events.next(501, BreakdownWhy::SoftLine) == BreakdownWhy::SoftLine, "a line the watchdog asked for");
        check(events.next(502, BreakdownWhy::AfterRelease) == BreakdownWhy::AfterRelease, "a line after a release");

        Biscotti::BreakdownSchedule periodic(breakdown("1"), 10);
        periodic.next(0, BreakdownWhy::None);
        check(periodic.next(3, BreakdownWhy::None) == BreakdownWhy::Start, "the periodic schedule starts the same");
        check(periodic.next(12.9, BreakdownWhy::None) == BreakdownWhy::None, "nothing before a period");
        check(periodic.next(13, BreakdownWhy::None) == BreakdownWhy::Periodic, "one after a period");
        check(periodic.next(15, BreakdownWhy::HardLine) == BreakdownWhy::HardLine && periodic.next(24.9, BreakdownWhy::None) == BreakdownWhy::None,
            "a requested line restarts the period");
        check(periodic.next(25, BreakdownWhy::None) == BreakdownWhy::Periodic, "and the next one is a period after it");

        Biscotti::BreakdownSchedule quiet(breakdown(nullptr), 0);
        quiet.next(0, BreakdownWhy::None);
        quiet.next(3, BreakdownWhy::None);
        check(quiet.next(1000, BreakdownWhy::None) == BreakdownWhy::None, "WEBKIT_MEMORY_LOG_S=0 leaves the event lines alone");

        Biscotti::BreakdownSchedule off(breakdown("0"), 10);
        check(off.next(0, BreakdownWhy::None) == BreakdownWhy::None && off.next(50, BreakdownWhy::SoftLine) == BreakdownWhy::None, "off asks for nothing");
        check(!strcmp(Biscotti::breakdownWhyName(BreakdownWhy::Start), "after start") && !strcmp(Biscotti::breakdownWhyName(BreakdownWhy::HardLine), "hard line crossed"),
            "each reason has a name");
    }

    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
