/*
 * clock.c on the Mac: the offset from env.txt and from nn::act, daylight saving from act's time
 * zone, the console's ticks as Unix time, what Date: headers do to the clock, and reads that come
 * before malloc is set up, from inside the decision and from several threads at once.
 */

#include "wiiucompat.h"

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

void wiiu_clock_fake(uint64_t ticks, int actOk, int64_t actRaw);
int wiiu_clock_fake_hooks(int heapReady, int reenter, int64_t* reentered);
void wiiu_clock_fake_zone(const char* id);
void wiiu_clock_fake_ticks(uint64_t ticks);
int wiiu_clock_gettime(clockid_t clock, struct timespec* time);
int wiiu_clock_getres(clockid_t clock, struct timespec* resolution);
int wiiu_clock_settime(clockid_t clock, const struct timespec* time);

static int failures;
static int movedCalls;
static int movedMinutes;

static void moved(int minutes)
{
    ++movedCalls;
    movedMinutes = minutes;
}

#define CHECK(condition, ...)                          \
    do {                                               \
        if (!(condition)) {                            \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
            fprintf(stderr, __VA_ARGS__);              \
            fputc('\n', stderr);                       \
            ++failures;                                \
        }                                              \
    } while (0)

#define HZ 62156250ULL
// 2026-09-30 19:54:00 as the console's clock has it, in ticks since 2000-01-01.
#define LOCAL_SECONDS (1790798040LL - 946684800LL)
// The same moment in UTC, in CDT.
#define UTC_SECONDS (1790798040LL + 5 * 3600)

static void expectEnv(const char* text, int ok, int minutes)
{
    int got = 12345;
    int result = wiiu_clock_offset_from_env(text, &got);
    CHECK(result == ok, "env \"%s\": %d, wanted %d", text ? text : "(null)", result, ok);
    if (ok)
        CHECK(got == minutes, "env \"%s\": %d min, wanted %d", text, got, minutes);
    else
        CHECK(got == 12345, "env \"%s\" changed minutes", text ? text : "(null)");
}

static void expectAct(int64_t raw, int ok, int minutes)
{
    int got = 12345;
    int result = wiiu_clock_offset_from_act(raw, &got);
    CHECK(result == ok, "act %lld: %d, wanted %d", (long long)raw, result, ok);
    if (ok)
        CHECK(got == minutes, "act %lld: %d min, wanted %d", (long long)raw, got, minutes);
}

static void expectSkew(int64_t server, int64_t clock, int verdict)
{
    int64_t skew = 0;
    int got = wiiu_clock_judge_skew(server, clock, &skew);
    CHECK(got == verdict, "skew %lld: verdict %d, wanted %d", (long long)(server - clock), got, verdict);
    CHECK(skew == server - clock, "skew %lld came back %lld", (long long)(server - clock), (long long)skew);
}

static int64_t now(void)
{
    struct timespec time;
    wiiu_clock_realtime(&time);
    return time.tv_sec;
}

// A wall time as Unix seconds read as UTC, the way the console's clock reads.
static int64_t wall(int year, int month, int day, int hour, int minute, int second)
{
    struct tm parts = { .tm_year = year - 1900, .tm_mon = month - 1, .tm_mday = day, .tm_hour = hour, .tm_min = minute,
        .tm_sec = second };
    return (int64_t)timegm(&parts);
}

static uint64_t ticksAt(int64_t local)
{
    return (uint64_t)(local - 946684800LL) * HZ;
}

static void expectRule(const char* id, int64_t local, int minutes)
{
    const struct wiiu_clock_rule* rule = wiiu_clock_zone_rule(id);
    CHECK(rule, "%s has no rule", id);
    if (!rule)
        return;
    int got = wiiu_clock_rule_offset(rule, local);
    CHECK(got == minutes, "%s at %lld: %d min, wanted %d", id, (long long)local, got, minutes);
}

// The console's clock at local, act's offset and time zone: what the clock decides and reads.
static void expectUtc(const char* id, int actMinutes, int64_t local, int minutes, char from)
{
    int got = 12345;
    wiiu_clock_fake(ticksAt(local), 1, actMinutes * 60000000LL);
    wiiu_clock_fake_zone(id);
    const char* source = wiiu_clock_start(&got);
    char copied[65];
    CHECK(wiiu_clock_copy_zone(copied, sizeof(copied)) && !strcmp(copied, id), "zone copy for %s", id);
    char shortCopy[2] = "x";
    CHECK(!wiiu_clock_copy_zone(shortCopy, sizeof(shortCopy)) && !shortCopy[0], "short zone copy for %s", id);
    CHECK(!wiiu_clock_copy_zone(NULL, 0), "null zone copy");
    CHECK(got == minutes && source[0] == from, "%s, act %d, at %lld: %d from %s, wanted %d from %c", id, actMinutes,
        (long long)local, got, source, minutes, from);
    CHECK(now() == local - minutes * 60, "%s, act %d, at %lld reads %lld, wanted %lld", id, actMinutes, (long long)local,
        (long long)now(), (long long)(local - minutes * 60));
}

// A lookup that knows three zones, with US/Central as an alias, at a summer now: Chicago's offsets
// now and half a year on, Kolkata's, and Mexico City as ICU 70 has it, with daylight saving the
// clock's table doesn't have.
static int fakeLookup(const char* id, char* canonical, size_t size, int minutes[2])
{
    static const struct {
        const char* id;
        const char* canonical;
        int now;
        int later;
    } zones[] = {
        { "America/Chicago", "America/Chicago", -300, -360 },
        { "US/Central", "America/Chicago", -300, -360 },
        { "Asia/Kolkata", "Asia/Kolkata", 330, 330 },
        { "America/Mexico_City", "America/Mexico_City", -300, -360 },
    };
    for (unsigned i = 0; i < sizeof(zones) / sizeof(zones[0]); ++i) {
        if (strcmp(id, zones[i].id))
            continue;
        snprintf(canonical, size, "%s", zones[i].canonical);
        minutes[0] = zones[i].now;
        minutes[1] = zones[i].later;
        return 1;
    }
    return 0;
}

static void expectPick(const char* enabled, const char* override, const char* source, const char* id, int clockNow,
    int clockLater, int result, const char* zone)
{
    char got[64] = "x";
    int clock[2] = { clockNow, clockLater };
    int minutes[2] = { 12345, 12345 };
    int picked = wiiu_clock_pick_zone(enabled, override, source, id, clock, fakeLookup, got, sizeof(got), minutes);
    CHECK(picked == result && !strcmp(got, zone), "pick %s/%s/%s/%s at %d and %d: %d \"%s\", wanted %d \"%s\"",
        enabled ? enabled : "-", override ? override : "-", source, id ? id : "-", clockNow, clockLater, picked, got,
        result, zone);
    if (result == WIIU_ZONE_DISAGREES)
        CHECK(minutes[0] != 12345 && minutes[1] != 12345 && (minutes[0] != clockNow || minutes[1] != clockLater),
            "pick disagreement gave %d and %d min", minutes[0], minutes[1]);
}

#define THREADS 8
#define READS 20000

struct reader {
    pthread_t thread;
    int bad;
    int backwards;
};

static int waiting;

static void* readMany(void* argument)
{
    struct reader* reader = argument;
    // All of them start reading together.
    __atomic_sub_fetch(&waiting, 1, __ATOMIC_ACQ_REL);
    while (__atomic_load_n(&waiting, __ATOMIC_ACQUIRE))
        ;
    int64_t last = 0;
    for (int i = 0; i < READS; ++i) {
        int64_t seen = now();
        if (seen != UTC_SECONDS && seen != UTC_SECONDS - 5 * 3600)
            ++reader->bad;
        if (seen < last)
            ++reader->backwards;
        last = seen;
    }
    return NULL;
}

int main(void)
{
    expectEnv("-300", 1, -300);
    expectEnv("+330", 1, 330);
    expectEnv("0", 1, 0);
    expectEnv("840", 1, 840);
    expectEnv("-840", 1, -840);
    expectEnv("841", 0, 0);
    expectEnv("-5h", 0, 0);
    expectEnv("", 0, 0);
    expectEnv(NULL, 0, 0);

    // Microseconds, as Cemu hands it out, and seconds.
    expectAct(-18000000000LL, 1, -300);
    expectAct(19800000000LL, 1, 330);
    expectAct(-18000, 1, -300);
    expectAct(0, 1, 0);
    expectAct(-21600000001LL, 0, 0);
    expectAct(-60000000000LL, 0, 0);
    expectAct(-18030, 0, 0);

    struct timespec time;
    // newlib returns what these do, so a failure is -1 with errno set.
    wiiu_clock_fake_ticks(HZ * 3 + HZ / 2);
    CHECK(wiiu_clock_gettime(CLOCK_MONOTONIC, &time) == 0 && time.tv_sec == 3 && time.tv_nsec == 500000000,
        "monotonic %lld.%09ld", (long long)time.tv_sec, time.tv_nsec);
    errno = 0;
    CHECK(wiiu_clock_gettime((clockid_t)99, &time) == -1 && errno == EINVAL, "unknown clock: errno %d", errno);
    errno = 0;
    CHECK(wiiu_clock_getres((clockid_t)99, &time) == -1 && errno == EINVAL, "unknown clock's resolution: errno %d", errno);
    CHECK(wiiu_clock_getres(CLOCK_MONOTONIC, &time) == 0 && time.tv_sec == 0 && time.tv_nsec == 17, "resolution %ld ns",
        time.tv_nsec);
    CHECK(wiiu_clock_getres(CLOCK_REALTIME, NULL) == 0, "resolution with no struct failed");
    errno = 0;
    CHECK(wiiu_clock_settime(CLOCK_REALTIME, &time) == -1 && errno == EPERM, "settime: errno %d", errno);
    errno = 0;
    CHECK(wiiu_clock_settime((clockid_t)99, &time) == -1 && errno == EINVAL, "settime on an unknown clock: errno %d", errno);

    wiiu_clock_split(0, HZ, 0, &time);
    CHECK(time.tv_sec == 946684800 && time.tv_nsec == 0, "the console's epoch is %lld", (long long)time.tv_sec);
    wiiu_clock_split((uint64_t)LOCAL_SECONDS * HZ + HZ / 2, HZ, 5 * 3600, &time);
    CHECK(time.tv_sec == UTC_SECONDS && time.tv_nsec == 500000000, "19:54 CDT is %lld.%09ld", (long long)time.tv_sec,
        time.tv_nsec);
    wiiu_clock_split((uint64_t)LOCAL_SECONDS * HZ + HZ - 1, HZ, -330 * 60, &time);
    CHECK(time.tv_nsec < 1000000000 && time.tv_sec == 1790798040LL - 330 * 60, "IST: %lld.%09ld",
        (long long)time.tv_sec, time.tv_nsec);

    // Ticks to milliseconds the way coreinit's OSTicksToMilliseconds does it (ticks * 1000 first)
    // wraps a uint64 at today's tick count and reads 2007. The split divides first.
    uint64_t todayTicks = (uint64_t)LOCAL_SECONDS * HZ;
    CHECK(todayTicks * 1000 / HZ != todayTicks / HZ * 1000 + todayTicks % HZ * 1000 / HZ,
        "the multiply-first form should wrap at today's ticks");
    wiiu_clock_split(todayTicks, HZ, 0, &time);
    CHECK(time.tv_sec == LOCAL_SECONDS + 946684800LL && (uint64_t)time.tv_sec * 1000 > 1700000000000ULL, "today as unix ms is %lld",
        (long long)time.tv_sec * 1000);
    // The edges: the last second a signed 32-bit time_t holds, the first it doesn't, the last 32-bit
    // unsigned second, and a date far past it. None of them can wrap a 64-bit read.
    static const int64_t edges[] = { 2147483647LL, 2147483648LL, 4294967295LL, 4294967296LL, 32503680000LL };
    for (unsigned i = 0; i < sizeof edges / sizeof edges[0]; ++i) {
        wiiu_clock_split((uint64_t)(edges[i] - 946684800LL) * HZ + HZ - 1, HZ, 0, &time);
        CHECK(time.tv_sec == edges[i] && time.tv_nsec < 1000000000 && time.tv_nsec >= 999999000, "edge %lld is %lld.%09ld",
            (long long)edges[i], (long long)time.tv_sec, time.tv_nsec);
    }
    wiiu_clock_split(HZ - 1, HZ, 0, &time);
    CHECK(time.tv_sec == 946684800LL && time.tv_nsec >= 999999000, "the last tick of 2000-01-01 00:00:00");

    expectSkew(1000, 1000, WIIU_CLOCK_SKEW_AGREES);
    expectSkew(1060, 1000, WIIU_CLOCK_SKEW_AGREES);
    expectSkew(940, 1000, WIIU_CLOCK_SKEW_AGREES);
    expectSkew(1061, 1000, WIIU_CLOCK_SKEW_APPLY);
    expectSkew(1000 + 3600, 1000, WIIU_CLOCK_SKEW_APPLY);
    expectSkew(1000 + 14 * 3600, 1000, WIIU_CLOCK_SKEW_APPLY);
    expectSkew(1000 + 14 * 3600 + 1, 1000, WIIU_CLOCK_SKEW_TOO_FAR);
    expectSkew(1000 + 30LL * 365 * 86400, 1000, WIIU_CLOCK_SKEW_TOO_FAR);
    expectSkew(1000 - 3600, 1000, WIIU_CLOCK_SKEW_BEHIND);
    expectSkew(1000 - 15 * 3600, 1000, WIIU_CLOCK_SKEW_TOO_FAR);

    // The console's clock 19:54 CDT and act's offset right: UTC, and a Date: that agrees.
    int minutes = 0;
    wiiu_clock_on_move(moved);
    wiiu_clock_fake((uint64_t)LOCAL_SECONDS * HZ, 1, -18000000000LL);
    const char* source = wiiu_clock_start(&minutes);
    CHECK(minutes == -300 && source[0] == 'a', "act start: %d from %s", minutes, source);
    CHECK(now() == UTC_SECONDS, "act's -300 gives %lld", (long long)now());
    wiiu_clock_server_date(UTC_SECONDS + 2, "agrees.example");
    CHECK(now() == UTC_SECONDS, "a Date that agrees moved the clock to %lld", (long long)now());

    // act on standard time, -360, and no time zone: an hour ahead. One host can't take it back,
    // however often it says so, and two that disagree can't either. Two that agree do, once.
    wiiu_clock_fake((uint64_t)LOCAL_SECONDS * HZ, 1, -21600000000LL);
    wiiu_clock_start(&minutes);
    CHECK(now() == UTC_SECONDS + 3600, "act's -360 gives %lld", (long long)now());
    CHECK(wiiu_clock_zone_minutes() == -360, "the clock shows %d before any move", wiiu_clock_zone_minutes());
    movedCalls = 0;
    wiiu_clock_server_date(UTC_SECONDS, "behind.example");
    wiiu_clock_server_date(UTC_SECONDS + 1, "behind.example");
    CHECK(now() == UTC_SECONDS + 3600, "one host behind moved the clock to %lld", (long long)now());
    wiiu_clock_server_date(UTC_SECONDS - 3600, "further.example");
    CHECK(now() == UTC_SECONDS + 3600, "two hosts that disagree moved the clock to %lld", (long long)now());
    wiiu_clock_server_date(UTC_SECONDS + 1, "second.example");
    CHECK(now() == UTC_SECONDS + 3600, "a host that disagrees with the last moved the clock to %lld", (long long)now());
    struct timespec before, after;
    wiiu_clock_gettime(CLOCK_MONOTONIC, &before);
    wiiu_clock_server_date(UTC_SECONDS + 1, "third.example");
    CHECK(now() == UTC_SECONDS + 1, "two hosts that agree left the clock at %lld", (long long)now());
    // The move takes an hour off the wall clock and nothing off CLOCK_MONOTONIC, which WebKit's
    // MonotonicTime reads, so its timers and animations don't wait an hour.
    wiiu_clock_gettime(CLOCK_MONOTONIC, &after);
    CHECK(after.tv_sec == before.tv_sec && after.tv_nsec == before.tv_nsec
            && before.tv_sec == (time_t)LOCAL_SECONDS,
        "CLOCK_MONOTONIC went from %lld.%09ld to %lld.%09ld across the move", (long long)before.tv_sec,
        before.tv_nsec, (long long)after.tv_sec, after.tv_nsec);
    // JavaScript's time zone follows: the console's clock shows CDT, -300, not act's -360.
    CHECK(movedCalls == 1 && movedMinutes == -300, "the move told %d times, last %d", movedCalls, movedMinutes);
    CHECK(wiiu_clock_zone_minutes() == -300, "the clock shows %d after the move", wiiu_clock_zone_minutes());
    wiiu_clock_server_date(UTC_SECONDS, "agrees.example");
    wiiu_clock_server_date(UTC_SECONDS - 3600, "late.example");
    wiiu_clock_server_date(UTC_SECONDS - 3600, "later.example");
    CHECK(now() == UTC_SECONDS + 1, "Dates after one agreed moved the clock to %lld", (long long)now());

    // Twenty minutes ahead isn't a wrong offset, so two hosts don't move it.
    wiiu_clock_fake((uint64_t)(LOCAL_SECONDS + 1200) * HZ, 1, -18000000000LL);
    wiiu_clock_server_date(UTC_SECONDS, "one.example");
    wiiu_clock_server_date(UTC_SECONDS, "two.example");
    CHECK(now() == UTC_SECONDS + 1200, "twenty minutes ahead moved the clock to %lld", (long long)now());
    CHECK(movedCalls == 1, "no move told %d times", movedCalls);

    // The first Date: ahead moves it up alone, here too far. Taking that back waits a minute.
    wiiu_clock_fake((uint64_t)LOCAL_SECONDS * HZ, 0, 0);
    wiiu_clock_server_date(UTC_SECONDS + 3600, "first.example");
    CHECK(now() == UTC_SECONDS + 3600, "the first Date ahead left the clock at %lld", (long long)now());
    CHECK(movedCalls == 2 && movedMinutes == -360, "the first move told %d times, last %d", movedCalls, movedMinutes);
    wiiu_clock_server_date(UTC_SECONDS, "one.example");
    wiiu_clock_server_date(UTC_SECONDS, "two.example");
    CHECK(now() == UTC_SECONDS + 3600, "a second move within a minute left the clock at %lld", (long long)now());
    wiiu_clock_fake_ticks((uint64_t)(LOCAL_SECONDS + 61) * HZ);
    wiiu_clock_server_date(UTC_SECONDS + 61, "two.example");
    CHECK(now() == UTC_SECONDS + 61, "a minute later the clock is %lld", (long long)now());
    CHECK(movedCalls == 3 && movedMinutes == -300, "taking it back told %d times, last %d", movedCalls, movedMinutes);

    // One host ten minutes fast moves a right clock up alone. Two that agree a minute later take
    // it back, though that isn't whole hours.
    wiiu_clock_fake((uint64_t)LOCAL_SECONDS * HZ, 1, -18000000000LL);
    wiiu_clock_start(&minutes);
    wiiu_clock_server_date(UTC_SECONDS + 600, "fast.example");
    CHECK(now() == UTC_SECONDS + 600, "a host ten minutes fast left the clock at %lld", (long long)now());
    wiiu_clock_fake_ticks((uint64_t)(LOCAL_SECONDS + 61) * HZ);
    wiiu_clock_server_date(UTC_SECONDS + 61, "one.example");
    wiiu_clock_server_date(UTC_SECONDS + 61, "two.example");
    CHECK(now() == UTC_SECONDS + 61, "two hosts after a fast one left the clock at %lld", (long long)now());

    // Pairs that agree on 14 hours back, a minute apart, move it 14 hours in all, not 28.
    wiiu_clock_fake((uint64_t)LOCAL_SECONDS * HZ, 1, -18000000000LL);
    wiiu_clock_start(&minutes);
    wiiu_clock_server_date(UTC_SECONDS - 14 * 3600, "one.example");
    wiiu_clock_server_date(UTC_SECONDS - 14 * 3600, "two.example");
    CHECK(now() == UTC_SECONDS - 14 * 3600, "a pair 14 hours back left the clock at %lld", (long long)now());
    wiiu_clock_fake_ticks((uint64_t)(LOCAL_SECONDS + 61) * HZ);
    wiiu_clock_server_date(UTC_SECONDS + 61 - 28 * 3600, "three.example");
    wiiu_clock_server_date(UTC_SECONDS + 61 - 28 * 3600, "four.example");
    CHECK(now() == UTC_SECONDS + 61 - 14 * 3600, "a second pair 14 hours back left the clock at %lld", (long long)now());

    // Daylight saving from act's time zone. The table and the rule's math first, winter and
    // summer, and right at each change: 2026 in US Central, Germany, Britain, New South Wales and
    // the half-hour zones, South Australia, Newfoundland and Lord Howe with its half-hour change.
    expectRule("America/Chicago", wall(2026, 1, 15, 12, 0, 0), -360);
    expectRule("America/Chicago", wall(2026, 7, 15, 12, 0, 0), -300);
    expectRule("America/Chicago", wall(2026, 3, 8, 1, 59, 59), -360);
    expectRule("America/Chicago", wall(2026, 3, 8, 3, 0, 0), -300);
    expectRule("America/Chicago", wall(2026, 11, 1, 0, 59, 59), -300);
    expectRule("America/Chicago", wall(2026, 11, 1, 1, 30, 0), -300);
    expectRule("America/Chicago", wall(2026, 11, 1, 2, 0, 0), -360);
    expectRule("America/Chicago", wall(2026, 12, 31, 23, 59, 59), -360);
    expectRule("Europe/Berlin", wall(2026, 1, 15, 12, 0, 0), 60);
    expectRule("Europe/Berlin", wall(2026, 7, 15, 12, 0, 0), 120);
    expectRule("Europe/Berlin", wall(2026, 3, 29, 1, 59, 59), 60);
    expectRule("Europe/Berlin", wall(2026, 3, 29, 3, 0, 0), 120);
    expectRule("Europe/Berlin", wall(2026, 10, 25, 2, 59, 59), 120);
    expectRule("Europe/Berlin", wall(2026, 10, 25, 3, 0, 0), 60);
    expectRule("Europe/London", wall(2026, 1, 15, 12, 0, 0), 0);
    expectRule("Europe/London", wall(2026, 7, 15, 12, 0, 0), 60);
    expectRule("Australia/Sydney", wall(2026, 1, 15, 12, 0, 0), 660);
    expectRule("Australia/Sydney", wall(2026, 7, 15, 12, 0, 0), 600);
    expectRule("Australia/Sydney", wall(2026, 4, 5, 2, 59, 59), 660);
    expectRule("Australia/Sydney", wall(2026, 4, 5, 3, 0, 0), 600);
    expectRule("Australia/Sydney", wall(2026, 10, 4, 1, 59, 59), 600);
    expectRule("Australia/Sydney", wall(2026, 10, 4, 3, 0, 0), 660);
    expectRule("Australia/Adelaide", wall(2026, 1, 15, 12, 0, 0), 630);
    expectRule("Australia/Adelaide", wall(2026, 7, 15, 12, 0, 0), 570);
    expectRule("Australia/Lord_Howe", wall(2026, 1, 15, 12, 0, 0), 660);
    expectRule("Australia/Lord_Howe", wall(2026, 7, 15, 12, 0, 0), 630);
    expectRule("America/St_Johns", wall(2026, 1, 15, 12, 0, 0), -210);
    expectRule("America/St_Johns", wall(2026, 7, 15, 12, 0, 0), -150);
    expectRule("Pacific/Auckland", wall(2027, 1, 15, 12, 0, 0), 780);
    expectRule("Pacific/Auckland", wall(2027, 7, 15, 12, 0, 0), 720);
    CHECK(!wiiu_clock_zone_rule("Asia/Kolkata"), "Kolkata has a rule");
    CHECK(!wiiu_clock_zone_rule("Mars/Olympus"), "Mars has a rule");
    CHECK(!wiiu_clock_zone_rule(""), "an empty id has a rule");
    for (unsigned i = 1; i < wiiu_clock_zone_count; ++i)
        CHECK(strcmp(wiiu_clock_zones[i - 1].id, wiiu_clock_zones[i].id) < 0, "zones out of order at %s",
            wiiu_clock_zones[i].id);
    CHECK(wiiu_clock_offset_from_zone("America/Chicago", -360), "Chicago at -360");
    CHECK(wiiu_clock_offset_from_zone("America/Chicago", -300), "Chicago at -300");
    CHECK(!wiiu_clock_offset_from_zone("America/Chicago", -180), "Chicago at -180");
    CHECK(!wiiu_clock_offset_from_zone("Europe/London", -300), "London at -300");

    // The whole clock with act as the console has it, a zone and one offset for the year. The
    // console's clock as clockmalloc-run1 read it, 21:44:11 CDT, comes out 02:44:11 UTC.
    expectUtc("America/Chicago", -360, 1790804651LL, -300, 'z');
    expectUtc("America/Chicago", -360, wall(2026, 1, 15, 12, 0, 0), -360, 'z');
    expectUtc("Europe/Berlin", 60, wall(2026, 7, 15, 12, 0, 0), 120, 'z');
    expectUtc("Europe/Berlin", 60, wall(2026, 1, 15, 12, 0, 0), 60, 'z');
    expectUtc("Australia/Sydney", 600, wall(2026, 1, 15, 12, 0, 0), 660, 'z');
    expectUtc("Australia/Sydney", 600, wall(2026, 7, 15, 12, 0, 0), 600, 'z');
    expectUtc("Australia/Adelaide", 630, wall(2026, 1, 15, 12, 0, 0), 630, 'z');
    expectUtc("Australia/Adelaide", 630, wall(2026, 7, 15, 12, 0, 0), 570, 'z');
    expectUtc("America/St_Johns", -210, wall(2026, 7, 15, 12, 0, 0), -150, 'z');
    expectUtc("America/St_Johns", -210, wall(2026, 1, 15, 12, 0, 0), -210, 'z');
    expectUtc("Asia/Kolkata", 330, wall(2026, 7, 15, 12, 0, 0), 330, 'a');
    // Cemu: a stand-in zone with the Mac's own offset, which act keeps.
    expectUtc("Europe/London", -300, wall(2026, 7, 15, 12, 0, 0), -300, 'a');
    // A rule doesn't move the clock while it runs, since the console's clock doesn't change.
    wiiu_clock_fake_ticks(ticksAt(wall(2026, 7, 15, 12, 0, 0)));
    wiiu_clock_fake(ticksAt(wall(2026, 11, 1, 1, 0, 0)), 1, -21600000000LL);
    wiiu_clock_fake_zone("America/Chicago");
    wiiu_clock_start(&minutes);
    wiiu_clock_fake_ticks(ticksAt(wall(2026, 11, 1, 2, 30, 0)));
    CHECK(now() == wall(2026, 11, 1, 2, 30, 0) + 300 * 60, "past the change the clock reads %lld", (long long)now());

    // The console's clock ten minutes slow: the first Date: moves it up, and only the first.
    wiiu_clock_fake((uint64_t)(LOCAL_SECONDS - 600) * HZ, 1, -18000000000LL);
    wiiu_clock_start(&minutes);
    CHECK(now() == UTC_SECONDS - 600, "ten minutes slow gives %lld", (long long)now());
    wiiu_clock_server_date(UTC_SECONDS, "ahead.example");
    CHECK(now() == UTC_SECONDS, "the Date left the clock at %lld", (long long)now());
    wiiu_clock_server_date(UTC_SECONDS + 7200, "second.example");
    CHECK(now() == UTC_SECONDS, "a second Date moved the clock to %lld", (long long)now());

    // No act and no start call: the first read decides on none, and a Date: five hours ahead
    // brings it to UTC. One years ahead doesn't.
    wiiu_clock_fake((uint64_t)LOCAL_SECONDS * HZ, 0, 0);
    CHECK(now() == UTC_SECONDS - 5 * 3600, "no offset gives %lld", (long long)now());
    wiiu_clock_server_date(UTC_SECONDS, "five.example");
    CHECK(now() == UTC_SECONDS, "the Date left the clock at %lld", (long long)now());
    wiiu_clock_fake((uint64_t)LOCAL_SECONDS * HZ, 0, 0);
    wiiu_clock_server_date(UTC_SECONDS + 3LL * 365 * 86400, "years.example");
    CHECK(now() == UTC_SECONDS - 5 * 3600, "a Date years ahead moved the clock to %lld", (long long)now());

    // env.txt wins over act, and a Date: never moves it.
    wiiu_clock_fake((uint64_t)LOCAL_SECONDS * HZ, 1, -21600000000LL);
    setenv("WEBKIT_UTC_OFFSET_MIN", "-300", 1);
    source = wiiu_clock_start(&minutes);
    CHECK(minutes == -300 && source[0] == 'W', "env start: %d from %s", minutes, source);
    CHECK(now() == UTC_SECONDS, "env's -300 gives %lld", (long long)now());
    char envZone[65] = "x";
    CHECK(!wiiu_clock_copy_zone(envZone, sizeof(envZone)) && !envZone[0], "env start copied zone \"%s\"", envZone);
    wiiu_clock_server_date(UTC_SECONDS + 600, "env.example");
    CHECK(now() == UTC_SECONDS, "a Date moved env's clock to %lld", (long long)now());

    // A bad env value falls back to act, and with no act to none.
    setenv("WEBKIT_UTC_OFFSET_MIN", "five", 1);
    source = wiiu_clock_start(&minutes);
    CHECK(minutes == -360 && source[0] == 'a', "bad env: %d from %s", minutes, source);
    wiiu_clock_fake((uint64_t)LOCAL_SECONDS * HZ, 0, 0);
    source = wiiu_clock_start(&minutes);
    CHECK(minutes == 0 && source[0] == 'n', "no act, bad env: %d from %s", minutes, source);
    unsetenv("WEBKIT_UTC_OFFSET_MIN");

    // Before malloc is set up a read gets the console's clock as it is and asks act nothing. The
    // first read after decides.
    wiiu_clock_fake((uint64_t)LOCAL_SECONDS * HZ, 1, -18000000000LL);
    wiiu_clock_fake_hooks(0, 0, NULL);
    CHECK(now() == UTC_SECONDS - 5 * 3600, "a read inside malloc's setup gives %lld", (long long)now());
    CHECK(wiiu_clock_fake_hooks(0, 0, NULL) == 0, "a read inside malloc's setup asked act");
    CHECK(!wiiu_clock_decided(&minutes), "a read inside malloc's setup decided");
    wiiu_clock_fake_hooks(1, 0, NULL);
    CHECK(now() == UTC_SECONDS, "the first read after malloc's setup gives %lld", (long long)now());
    CHECK(wiiu_clock_fake_hooks(1, 0, NULL) == 1, "act wasn't asked once");
    source = wiiu_clock_decided(&minutes);
    CHECK(source && source[0] == 'a' && minutes == -300, "decided: %d from %s", minutes, source ? source : "nothing");

    // A read from inside the decision gets the clock as it is, and act is asked once.
    int64_t reentered = 0;
    wiiu_clock_fake((uint64_t)LOCAL_SECONDS * HZ, 1, -18000000000LL);
    wiiu_clock_fake_hooks(1, 1, NULL);
    CHECK(now() == UTC_SECONDS, "with a read inside act: %lld", (long long)now());
    int asked = wiiu_clock_fake_hooks(1, 0, &reentered);
    CHECK(asked == 1 && reentered == UTC_SECONDS - 5 * 3600, "inside act: asked %d, read %lld", asked,
        (long long)reentered);

    // Readers on several threads at once: one decides, the rest never wait, and each one sees the
    // console's clock as it is until the decision, then UTC, never back.
    wiiu_clock_fake((uint64_t)LOCAL_SECONDS * HZ, 1, -18000000000LL);
    wiiu_clock_fake_hooks(1, 1, NULL);
    struct reader readers[THREADS] = { 0 };
    waiting = THREADS;
    for (int i = 0; i < THREADS; ++i)
        pthread_create(&readers[i].thread, NULL, readMany, &readers[i]);
    for (int i = 0; i < THREADS; ++i) {
        pthread_join(readers[i].thread, NULL);
        CHECK(!readers[i].bad && !readers[i].backwards, "reader %d: %d odd, %d backwards", i, readers[i].bad,
            readers[i].backwards);
    }
    asked = wiiu_clock_fake_hooks(1, 0, NULL);
    CHECK(asked == 1 && now() == UTC_SECONDS, "after the threads: act asked %d, clock %lld", asked, (long long)now());

    // JavaScript's named zone: off unless switched on, an override first, then the console's id
    // when its offset now is the clock's.
    expectPick(NULL, "America/Chicago", "zone", "America/Chicago", -300, -360, WIIU_ZONE_FIXED, "");
    expectPick("0", "America/Chicago", "zone", "America/Chicago", -300, -360, WIIU_ZONE_FIXED, "");
    expectPick("maybe", NULL, "zone", "America/Chicago", -300, -360, WIIU_ZONE_FIXED, "");
    expectPick("1", "US/Central", "zone", "Asia/Kolkata", 330, 330, WIIU_ZONE_OVERRIDE, "America/Chicago");
    expectPick("TRUE", "Asia/Kolkata", "WEBKIT_UTC_OFFSET_MIN", "", -300, -300, WIIU_ZONE_OVERRIDE, "Asia/Kolkata");
    expectPick("on", "Mars/Olympus", "zone", "America/Chicago", -300, -360, WIIU_ZONE_REFUSED, "");
    expectPick("1", "GMT-05:00", "zone", "America/Chicago", -300, -360, WIIU_ZONE_REFUSED, "");
    expectPick("1", "", "zone", "America/Chicago", -300, -360, WIIU_ZONE_CONSOLE, "America/Chicago");
    expectPick("yes", NULL, "act", "Asia/Kolkata", 330, 330, WIIU_ZONE_CONSOLE, "Asia/Kolkata");
    expectPick("1", NULL, "WEBKIT_UTC_OFFSET_MIN", "America/Chicago", -300, -360, WIIU_ZONE_ENV_OFFSET, "");
    expectPick("1", NULL, "none", "", 0, 0, WIIU_ZONE_NO_ID, "");
    expectPick("1", NULL, "act", "Nowhere/Town", -300, -300, WIIU_ZONE_NO_ID, "");
    expectPick("1", NULL, "act", "America/Chicago", -360, -360, WIIU_ZONE_DISAGREES, "America/Chicago");
    expectPick("1", NULL, "act", "America/Mexico_City", -360, -360, WIIU_ZONE_DISAGREES, "America/Mexico_City");
    expectPick("1", NULL, "act", "America/Mexico_City", -300, -300, WIIU_ZONE_DISAGREES, "America/Mexico_City");

    // The clock's offset half a year on follows the rule it took, and stays put without one.
    wiiu_clock_fake(ticksAt(wall(2026, 1, 15, 12, 0, 0)), 1, -360 * 60000000LL);
    wiiu_clock_fake_zone("America/Chicago");
    wiiu_clock_start(&minutes);
    int later = wiiu_clock_zone_minutes_later(WIIU_ZONE_LATER_DAYS);
    CHECK(minutes == -360 && later == -300, "Chicago in January: %d, later %d", minutes, later);
    wiiu_clock_fake(ticksAt(wall(2026, 7, 15, 12, 0, 0)), 1, 600 * 60000000LL);
    wiiu_clock_fake_zone("Australia/Sydney");
    wiiu_clock_start(&minutes);
    later = wiiu_clock_zone_minutes_later(WIIU_ZONE_LATER_DAYS);
    CHECK(minutes == 600 && later == 660, "Sydney in July: %d, later %d", minutes, later);
    wiiu_clock_fake(ticksAt(wall(2026, 7, 15, 12, 0, 0)), 1, -360 * 60000000LL);
    wiiu_clock_fake_zone("America/Mexico_City");
    wiiu_clock_start(&minutes);
    later = wiiu_clock_zone_minutes_later(WIIU_ZONE_LATER_DAYS);
    CHECK(minutes == -360 && later == -360, "Mexico City in July: %d, later %d", minutes, later);

    if (failures) {
        fprintf(stderr, "%d failed\n", failures);
        return 1;
    }
    printf("clock-test: all passed\n");
    return 0;
}
