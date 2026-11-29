/*
 * gettimeofday and clock_gettime(CLOCK_REALTIME) in UTC. The console's clock keeps local time, and
 * wut's versions of these hand it out as if it were UTC, so west of Greenwich every certificate
 * issued in the last few hours is "not yet valid" and an expired one passes for as many more.
 *
 * These take the console's UTC offset off: WEBKIT_UTC_OFFSET_MIN when the environment has it, else
 * the one for act's time zone, else the offset nn::act keeps for the account, else none. act's
 * offset is one number for the whole year, from the time zone list the account was set up with,
 * while the console's clock is local wall time, daylight saving and all. So when act's time zone id
 * has a daylight saving rule in clockzones.c and act's offset is one of that zone's two, the rule
 * says which one holds when the offset is decided. It stays for the process: the console's clock
 * doesn't move by itself when daylight saving starts or ends.
 *
 * After that, HTTPS responses' Date: headers can move the clock. The first one ahead by more than
 * a minute moves it up. Any other move, back or ahead, takes two hosts whose Date: headers agree
 * within 5 seconds on a skew that's whole hours, at most 14 of them, and a minute since the last
 * move. Each Date: came over a connection whose certificate checked out, a host can't move it
 * alone, and whole hours is what a wrong offset looks like. Once one agrees they stop counting.
 *
 * dlmalloc's setup calls time() inside the process's first malloc, so a read never locks, allocates
 * or calls anything that could. A newlib lock would allocate: wut makes each one's mutex with
 * MEMAllocFromDefaultHeap the first time it's taken.
 *
 * wut's __syscall_gettod_r and __syscall_clock_* branch to __wut_gettod_r and __wut_clock_*, in two
 * archive members of their own. The ones here take the place of everything in both as long as this
 * file is in the link before libwut is searched, which malloc.c's reference to it sees to. If either
 * of wut's got linked as well, the link fails on the duplicate.
 */

#include "wiiucompat.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#ifdef __WIIU__
#include <coreinit/debug.h>
#include <coreinit/interrupts.h>
#include <coreinit/systeminfo.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <sys/reent.h>
#include <sys/time.h>
#define REPORT OSReport
#else
#include <sched.h>
#include <stdio.h>
#define REPORT(...) fprintf(stderr, __VA_ARGS__)
#endif

#define ZONE_ID_SIZE 65

// Seconds from the Unix epoch to the console's, 2000-01-01.
#define CONSOLE_EPOCH 946684800LL
#define MAX_OFFSET_SECONDS (14 * 3600)
#define SKEW_TOLERANCE_SECONDS 60
#define HOURS_TOLERANCE_SECONDS 300
#define HOSTS_AGREE_SECONDS 5
#define MOVE_GAP_SECONDS 60

int wiiu_clock_offset_from_env(const char* text, int* minutes)
{
    if (!text || !*text)
        return 0;
    char* end;
    long value = strtol(text, &end, 10);
    if (*end || value < -MAX_OFFSET_SECONDS / 60 || value > MAX_OFFSET_SECONDS / 60)
        return 0;
    *minutes = (int)value;
    return 1;
}

int wiiu_clock_offset_from_act(int64_t raw, int* minutes)
{
    // Microseconds, as Cemu has it. Anything 14 hours or less can only be seconds, since in
    // microseconds it would be under a minute.
    int64_t seconds = raw;
    if (raw > MAX_OFFSET_SECONDS || raw < -MAX_OFFSET_SECONDS) {
        if (raw % 1000000)
            return 0;
        seconds = raw / 1000000;
    }
    if (seconds > MAX_OFFSET_SECONDS || seconds < -MAX_OFFSET_SECONDS || seconds % 60)
        return 0;
    *minutes = (int)(seconds / 60);
    return 1;
}

int wiiu_clock_judge_skew(int64_t serverUtc, int64_t clockUtc, int64_t* skew)
{
    *skew = serverUtc - clockUtc;
    if (*skew >= -SKEW_TOLERANCE_SECONDS && *skew <= SKEW_TOLERANCE_SECONDS)
        return WIIU_CLOCK_SKEW_AGREES;
    if (*skew > MAX_OFFSET_SECONDS || *skew < -MAX_OFFSET_SECONDS)
        return WIIU_CLOCK_SKEW_TOO_FAR;
    if (*skew < 0)
        return WIIU_CLOCK_SKEW_BEHIND;
    return WIIU_CLOCK_SKEW_APPLY;
}

int wiiu_clock_whole_hours(int64_t skew)
{
    int64_t size = skew < 0 ? -skew : skew;
    int64_t hours = (size + 1800) / 3600;
    int64_t off = size - hours * 3600;
    return hours >= 1 && hours <= 14 && off >= -HOURS_TOLERANCE_SECONDS && off <= HOURS_TOLERANCE_SECONDS;
}

void wiiu_clock_split(uint64_t ticks, uint32_t hz, int64_t shift, struct timespec* time)
{
    time->tv_sec = (time_t)((int64_t)(ticks / hz) + CONSOLE_EPOCH + shift);
    time->tv_nsec = (long)((ticks % hz) * 1000000000ULL / hz);
}

const struct wiiu_clock_rule* wiiu_clock_zone_rule(const char* id)
{
    if (!id || !*id)
        return NULL;
    unsigned low = 0, high = wiiu_clock_zone_count;
    while (low < high) {
        unsigned middle = (low + high) / 2;
        int order = strcmp(id, wiiu_clock_zones[middle].id);
        if (!order)
            return wiiu_clock_zones[middle].rule;
        if (order < 0)
            high = middle;
        else
            low = middle + 1;
    }
    return NULL;
}

const struct wiiu_clock_rule* wiiu_clock_offset_from_zone(const char* id, int act_minutes)
{
    const struct wiiu_clock_rule* rule = wiiu_clock_zone_rule(id);
    if (rule && (rule->standard == act_minutes || rule->daylight == act_minutes))
        return rule;
    return NULL;
}

// Days from 1970-01-01 to a date in the proleptic Gregorian calendar, month 1 to 12.
static int64_t daysFromCivil(int64_t year, unsigned month, unsigned day)
{
    year -= month <= 2;
    int64_t era = (year >= 0 ? year : year - 399) / 400;
    unsigned yearOfEra = (unsigned)(year - era * 400);
    unsigned dayOfYear = (153 * (month > 2 ? month - 3 : month + 9) + 2) / 5 + day - 1;
    unsigned dayOfEra = yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear;
    return era * 146097 + (int64_t)dayOfEra - 719468;
}

static int64_t floorDiv(int64_t value, int64_t by)
{
    int64_t quotient = value / by;
    return quotient - (value % by < 0);
}

// When a change happens in a year, as local seconds in the time in effect before it.
static int64_t changeAt(int64_t year, const struct wiiu_clock_change* change)
{
    int64_t first = daysFromCivil(year, change->month, 1);
    int64_t next = change->month == 12 ? daysFromCivil(year + 1, 1, 1) : daysFromCivil(year, change->month + 1, 1);
    // 1970-01-01 was a Thursday.
    int64_t firstWeekday = first + 4 - floorDiv(first + 4, 7) * 7;
    int64_t day = first + (change->weekday - firstWeekday + 7) % 7 + 7 * (change->week - 1);
    while (day >= next)
        day -= 7;
    return day * 86400 + change->seconds;
}

int wiiu_clock_rule_offset(const struct wiiu_clock_rule* rule, int64_t local)
{
    int64_t days = floorDiv(local, 86400);
    int64_t year = 1970 + floorDiv(days * 400, 146097);
    if (daysFromCivil(year + 1, 1, 1) <= days)
        ++year;
    else if (daysFromCivil(year, 1, 1) > days)
        --year;
    int64_t start = changeAt(year, &rule->start);
    int64_t end = changeAt(year, &rule->end);
    int daylight = start < end ? local >= start && local < end : local >= start || local < end;
    return daylight ? rule->daylight : rule->standard;
}

#ifdef __WIIU__
// malloc.c's: whether dlmalloc has finished setting itself up. Its setup calls time().
extern int wiiu_malloc_ready(void);
// Deciding can block, so not with interrupts off, which is also how wut's malloc lock leaves them.
#define CAN_DECIDE() (wiiu_malloc_ready() && interruptsOn())
#define PAUSE() OSSleepTicks(OSMillisecondsToTicks(1))

// nn::act, which wut only declares for C++. Its Result comes back in r3.
extern int32_t Initialize__Q2_2nn3actFv(void);
extern int32_t Finalize__Q2_2nn3actFv(void);
extern int64_t GetUtcOffset__Q2_2nn3actFv(void);
extern int32_t GetTimeZoneId__Q2_2nn3actFPc(char* id);

// OSIsInterruptEnabled would do, but Cemu has no such call and answers 0.
static int interruptsOn(void)
{
    BOOL was = OSDisableInterrupts();
    OSRestoreInterrupts(was);
    return was;
}

static uint32_t timerHz(void)
{
    return OSGetSystemInfo()->busClockSpeed / 4;
}

static uint64_t localTicks(void)
{
    return (uint64_t)OSGetTime();
}

static uint64_t systemTicks(void)
{
    return (uint64_t)OSGetSystemTime();
}

// The offset and the time zone id, which is up to 64 characters.
static int actOffset(int64_t* raw, char* zone)
{
    if (Initialize__Q2_2nn3actFv() < 0)
        return 0;
    *raw = GetUtcOffset__Q2_2nn3actFv();
    if (GetTimeZoneId__Q2_2nn3actFPc(zone) < 0)
        zone[0] = 0;
    zone[ZONE_ID_SIZE - 1] = 0;
    Finalize__Q2_2nn3actFv();
    return 1;
}
#else
// On the Mac the console's side is what the test sets.
#define CAN_DECIDE() fakeHeapReady
#define PAUSE() sched_yield()

static uint64_t fakeTicks;
static int fakeActOk;
static int64_t fakeActRaw;
static const char* fakeZone;
static int fakeHeapReady = 1;
static int fakeActCalls;
static int fakeReenter;
static int64_t fakeReentered;
static void restart(void);

// Sets the console's clock and act's answer, and starts over as a new process would.
void wiiu_clock_fake(uint64_t ticks, int actOk, int64_t actRaw)
{
    fakeTicks = ticks;
    fakeActOk = actOk;
    fakeActRaw = actRaw;
    fakeActCalls = 0;
    fakeZone = NULL;
    restart();
}

// act's time zone id from here on, and the console's clock moved on without starting over.
void wiiu_clock_fake_zone(const char* id)
{
    fakeZone = id;
}

void wiiu_clock_fake_ticks(uint64_t ticks)
{
    fakeTicks = ticks;
}

// Whether malloc has finished its setup, and whether act reads the clock while it's asked, the way
// anything it calls could. Returns how many times act was asked and what that read got.
int wiiu_clock_fake_hooks(int heapReady, int reenter, int64_t* reentered)
{
    fakeHeapReady = heapReady;
    fakeReenter = reenter;
    if (reentered)
        *reentered = fakeReentered;
    return __atomic_load_n(&fakeActCalls, __ATOMIC_RELAXED);
}

static uint32_t timerHz(void)
{
    return 62156250;
}

static uint64_t localTicks(void)
{
    return fakeTicks;
}

static uint64_t systemTicks(void)
{
    return fakeTicks;
}

static int actOffset(int64_t* raw, char* zone)
{
    __atomic_fetch_add(&fakeActCalls, 1, __ATOMIC_RELAXED);
    if (fakeReenter) {
        struct timespec now;
        wiiu_clock_realtime(&now);
        fakeReentered = now.tv_sec;
    }
    *raw = fakeActRaw;
    snprintf(zone, ZONE_ID_SIZE, "%s", fakeZone ? fakeZone : "");
    return fakeActOk;
}
#endif

// Readers never wait and never take a lock, since time() runs inside malloc's first call, before
// anything that allocates can. Whoever moves state to DECIDING owns the fields below shift until
// it stores DECIDED. Readers only load shift, one word, so they get the old value or the new one.
enum { UNDECIDED, DECIDING, DECIDED };
static int state;
// Seconds added to the console's clock read as UTC: the Date: skew less the offset.
static int32_t shift;
static int offsetMinutes;
static int32_t skewSeconds;
static const char* source = "none";
static char zoneId[ZONE_ID_SIZE];
// The daylight saving rule the offset came from, when it came from one.
static const struct wiiu_clock_rule* zoneRule;
// For Date: headers: settled once one agrees, the moves so far, and the host still waiting for a
// second one to agree with its skew.
static int settled;
static int moves;
// The one move a single host made wasn't whole hours, so two agreeing hosts may take it back.
static int oddFirst;
static int64_t lastMove;
static uint32_t waitingHost;
static int64_t waitingSkew;
static int saidFar;
static int saidOdd;
static void (*movedCallback)(int minutes);

#ifndef __WIIU__
static void restart(void)
{
    state = UNDECIDED;
    shift = 0;
    offsetMinutes = 0;
    skewSeconds = 0;
    source = "none";
    zoneId[0] = 0;
    zoneRule = NULL;
    settled = 0;
    moves = 0;
    oddFirst = 0;
    lastMove = 0;
    waitingHost = 0;
    waitingSkew = 0;
    saidFar = 0;
    saidOdd = 0;
}
#endif

static int claim(int from)
{
    return __atomic_compare_exchange_n(&state, &from, DECIDING, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}

// For callers outside the allocator, which can wait for a decision in progress on another thread.
// Returns the state it took over from.
static int claimWaiting(void)
{
    for (;;) {
        int seen = __atomic_load_n(&state, __ATOMIC_RELAXED);
        if (seen != DECIDING && claim(seen))
            return seen;
        PAUSE();
    }
}

static void release(void)
{
    __atomic_store_n(&state, DECIDED, __ATOMIC_RELEASE);
}

static void setShift(void)
{
    __atomic_store_n(&shift, skewSeconds - offsetMinutes * 60, __ATOMIC_RELAXED);
}

static int64_t localSeconds(uint64_t ticks)
{
    return (int64_t)(ticks / timerHz()) + CONSOLE_EPOCH;
}

// Only with state held at DECIDING. getenv and nn::act can allocate, and a time() from inside
// either one sees DECIDING and gets the shift as it stands.
static void decide(void)
{
    int minutes = 0;
    const char* from = "none";
    int64_t raw = 0;
    char zone[ZONE_ID_SIZE] = "";
    const struct wiiu_clock_rule* found = NULL;
    const char* env = getenv("WEBKIT_UTC_OFFSET_MIN");
    if (wiiu_clock_offset_from_env(env, &minutes))
        from = "WEBKIT_UTC_OFFSET_MIN";
    else {
        if (env && *env)
            REPORT("clock: WEBKIT_UTC_OFFSET_MIN=%s isn't minutes within 14 hours, ignored\n", env);
        if (actOffset(&raw, zone)) {
            if (wiiu_clock_offset_from_act(raw, &minutes)) {
                from = "act";
                found = wiiu_clock_offset_from_zone(zone, minutes);
            } else
                REPORT("clock: act's UTC offset %lld isn't one, ignored\n", (long long)raw);
        }
    }
    int actMinutes = minutes;
    if (found) {
        minutes = wiiu_clock_rule_offset(found, localSeconds(localTicks()));
        from = "zone";
    }
    offsetMinutes = minutes;
    source = from;
    memcpy(zoneId, zone, sizeof(zoneId));
    zoneRule = found;
    setShift();
    if (found)
        REPORT("clock: UTC offset %d min from zone %s, %d standard and %d daylight saving, act %d (%lld)\n",
            minutes, zone, found->standard, found->daylight, actMinutes, (long long)raw);
    else if (!strcmp(from, "act")) {
        const struct wiiu_clock_rule* other = wiiu_clock_zone_rule(zone);
        if (other)
            REPORT("clock: UTC offset %d min from act (%lld), zone %s is %d and %d, act kept\n", minutes,
                (long long)raw, zone, other->standard, other->daylight);
        else
            REPORT("clock: UTC offset %d min from act (%lld), zone \"%s\" has no daylight saving rule\n", minutes,
                (long long)raw, zone);
    } else
        REPORT("clock: UTC offset %d min from %s\n", minutes, from);
}

// The first read after malloc is set up, with interrupts on, decides. Any other read before that,
// one from inside the decision and one on another thread while it runs all get the shift as it
// stands, 0 before any decision.
static int32_t currentShift(void)
{
    if (__atomic_load_n(&state, __ATOMIC_RELAXED) == UNDECIDED && CAN_DECIDE() && claim(UNDECIDED)) {
        decide();
        release();
    }
    return __atomic_load_n(&shift, __ATOMIC_RELAXED);
}

void wiiu_clock_realtime(struct timespec* time)
{
    int32_t current = currentShift();
    wiiu_clock_split(localTicks(), timerHz(), current, time);
}

const char* wiiu_clock_start(int* minutes)
{
    claimWaiting();
    decide();
    *minutes = offsetMinutes;
    const char* from = source;
    release();
    return from;
}

const char* wiiu_clock_decided(int* minutes)
{
    if (__atomic_load_n(&state, __ATOMIC_ACQUIRE) != DECIDED)
        return NULL;
    *minutes = offsetMinutes;
    return source;
}

static uint32_t hostHash(const char* host)
{
    uint32_t hash = 2166136261u;
    for (; *host; ++host)
        hash = (hash ^ (uint8_t)*host) * 16777619u;
    return hash ? hash : 1;
}

static void move(int64_t skew, int64_t at)
{
    skewSeconds += (int32_t)skew;
    setShift();
    ++moves;
    lastMove = at;
    waitingHost = 0;
}

// Only with state held at DECIDING, and not settled.
static void judgeDate(int64_t serverUtc, const char* host)
{
    uint64_t ticks = localTicks();
    int64_t at = localSeconds(ticks);
    struct timespec now;
    wiiu_clock_split(ticks, timerHz(), shift, &now);
    int64_t skew;
    int verdict = wiiu_clock_judge_skew(serverUtc, (int64_t)now.tv_sec, &skew);
    if (!strcmp(source, "WEBKIT_UTC_OFFSET_MIN")) {
        REPORT("clock: Date from %s is %lld s off, left as WEBKIT_UTC_OFFSET_MIN has it\n", host, (long long)skew);
        __atomic_store_n(&settled, 1, __ATOMIC_RELAXED);
        return;
    }
    if (verdict == WIIU_CLOCK_SKEW_AGREES) {
        REPORT("clock: Date from %s agrees within %lld s\n", host, (long long)skew);
        __atomic_store_n(&settled, 1, __ATOMIC_RELAXED);
        return;
    }
    if (verdict == WIIU_CLOCK_SKEW_TOO_FAR) {
        if (!saidFar)
            REPORT("clock: Date from %s is %lld s off, more than 14 hours, ignored\n", host, (long long)skew);
        saidFar = 1;
        return;
    }
    if (verdict == WIIU_CLOCK_SKEW_APPLY && !moves) {
        oddFirst = !wiiu_clock_whole_hours(skew);
        move(skew, at);
        REPORT("clock: Date from %s is %lld s ahead, clock moved up\n", host, (long long)skew);
        return;
    }
    if (!wiiu_clock_whole_hours(skew) && !(oddFirst && moves == 1)) {
        if (!saidOdd)
            REPORT("clock: Date from %s is %lld s %s, not whole hours, left alone\n", host,
                (long long)(skew < 0 ? -skew : skew), skew < 0 ? "behind" : "ahead");
        saidOdd = 1;
        return;
    }
    uint32_t id = hostHash(host);
    int64_t apart = skew - waitingSkew;
    if (waitingHost && waitingHost != id && apart >= -HOSTS_AGREE_SECONDS && apart <= HOSTS_AGREE_SECONDS) {
        if (moves && at - lastMove < MOVE_GAP_SECONDS)
            return;
        int64_t both = (skew + waitingSkew) / 2;
        if (skewSeconds + both > MAX_OFFSET_SECONDS || skewSeconds + both < -MAX_OFFSET_SECONDS)
            return;
        move(both, at);
        REPORT("clock: Date from %s and one before agree the clock is %lld s %s, clock moved %s\n", host,
            (long long)(both < 0 ? -both : both), both < 0 ? "ahead" : "behind", both < 0 ? "back" : "up");
        return;
    }
    if (!waitingHost)
        REPORT("clock: Date from %s is %lld s %s, waiting for another host to agree\n", host,
            (long long)(skew < 0 ? -skew : skew), skew < 0 ? "behind" : "ahead");
    waitingHost = id;
    waitingSkew = skew;
}

// The offset the console's clock shows: the offset less the whole hours the moves took, since whole
// hours are what a wrong offset looks like. Only with state held at DECIDING.
static int zoneMinutes(void)
{
    int32_t hours = (skewSeconds < 0 ? skewSeconds - 1799 : skewSeconds + 1799) / 3600;
    return offsetMinutes - hours * 60;
}

int wiiu_clock_zone_minutes(void)
{
    if (claimWaiting() == UNDECIDED)
        decide();
    int minutes = zoneMinutes();
    release();
    return minutes;
}

int wiiu_clock_zone_minutes_later(int days)
{
    if (claimWaiting() == UNDECIDED)
        decide();
    int minutes = zoneMinutes();
    if (zoneRule) {
        int64_t local = localSeconds(localTicks());
        minutes += wiiu_clock_rule_offset(zoneRule, local + days * 86400LL) - wiiu_clock_rule_offset(zoneRule, local);
    }
    release();
    return minutes;
}

int wiiu_clock_copy_zone(char* output, size_t size)
{
    if (!output || !size)
        return 0;
    if (claimWaiting() == UNDECIDED)
        decide();
    size_t length = strlen(zoneId);
    int fits = length && length < size;
    if (fits)
        memcpy(output, zoneId, length + 1);
    else
        output[0] = 0;
    release();
    return fits;
}

static int switchOn(const char* value)
{
    static const char* const on[] = { "1", "true", "on", "yes" };
    if (!value)
        return 0;
    for (unsigned i = 0; i < sizeof(on) / sizeof(on[0]); ++i) {
        if (!strcasecmp(value, on[i]))
            return 1;
    }
    return 0;
}

int wiiu_clock_pick_zone(const char* enabled, const char* override, const char* source, const char* console_id,
    const int clock_minutes[2], wiiu_clock_zone_lookup lookup, char* zone, size_t size, int zone_minutes[2])
{
    int minutes[2] = { 0, 0 };
    if (!zone || !size)
        return WIIU_ZONE_FIXED;
    zone[0] = 0;
    if (!switchOn(enabled))
        return WIIU_ZONE_FIXED;
    if (override && *override) {
        if (lookup(override, zone, size, minutes))
            return WIIU_ZONE_OVERRIDE;
        zone[0] = 0;
        return WIIU_ZONE_REFUSED;
    }
    if (source && !strcmp(source, "WEBKIT_UTC_OFFSET_MIN"))
        return WIIU_ZONE_ENV_OFFSET;
    if (!console_id || !*console_id || !lookup(console_id, zone, size, minutes)) {
        zone[0] = 0;
        return WIIU_ZONE_NO_ID;
    }
    zone_minutes[0] = minutes[0];
    zone_minutes[1] = minutes[1];
    if (minutes[0] != clock_minutes[0] || minutes[1] != clock_minutes[1])
        return WIIU_ZONE_DISAGREES;
    return WIIU_ZONE_CONSOLE;
}

void wiiu_clock_on_move(void (*moved)(int minutes))
{
    __atomic_store_n(&movedCallback, moved, __ATOMIC_RELEASE);
}

void wiiu_clock_server_date(int64_t serverUtc, const char* host)
{
    if (__atomic_load_n(&settled, __ATOMIC_RELAXED))
        return;
    if (claimWaiting() == UNDECIDED)
        decide();
    int before = moves;
    if (!settled)
        judgeDate(serverUtc, host);
    int moved = moves != before;
    int minutes = zoneMinutes();
    release();
    void (*callback)(int) = __atomic_load_n(&movedCallback, __ATOMIC_ACQUIRE);
    if (moved && callback)
        callback(minutes);
}

// What wut's clock calls do, but a failure sets errno and returns -1: newlib's clock_gettime,
// clock_getres and clock_settime return whatever these return. clock_settime always fails with
// EPERM, since the console's clock is the system's to set.
int wiiu_clock_gettime(clockid_t clock, struct timespec* time)
{
    if (clock == CLOCK_REALTIME) {
        wiiu_clock_realtime(time);
        return 0;
    }
    if (clock == CLOCK_MONOTONIC) {
        uint64_t ticks = systemTicks();
        uint32_t hz = timerHz();
        time->tv_sec = (time_t)(ticks / hz);
        time->tv_nsec = (long)((ticks % hz) * 1000000000ULL / hz);
        return 0;
    }
    errno = EINVAL;
    return -1;
}

int wiiu_clock_getres(clockid_t clock, struct timespec* resolution)
{
    if (clock != CLOCK_REALTIME && clock != CLOCK_MONOTONIC) {
        errno = EINVAL;
        return -1;
    }
    if (!resolution)
        return 0;
    uint32_t hz = timerHz();
    resolution->tv_sec = 0;
    resolution->tv_nsec = (long)((1000000000ULL + hz - 1) / hz);
    return 0;
}

int wiiu_clock_settime(clockid_t clock, const struct timespec* time)
{
    (void)time;
    errno = clock != CLOCK_REALTIME && clock != CLOCK_MONOTONIC ? EINVAL : EPERM;
    return -1;
}

#ifdef __WIIU__
int __wut_gettod_r(struct _reent* reent, struct timeval* time, struct timezone* zone)
{
    (void)reent;
    if (time) {
        struct timespec now;
        wiiu_clock_realtime(&now);
        time->tv_sec = now.tv_sec;
        time->tv_usec = now.tv_nsec / 1000;
    }
    if (zone) {
        zone->tz_minuteswest = 0;
        zone->tz_dsttime = 0;
    }
    return 0;
}

int __wut_clock_gettime(clockid_t clock, struct timespec* time)
{
    return wiiu_clock_gettime(clock, time);
}

int __wut_clock_getres(clockid_t clock, struct timespec* resolution)
{
    return wiiu_clock_getres(clock, resolution);
}

int __wut_clock_settime(clockid_t clock, const struct timespec* time)
{
    return wiiu_clock_settime(clock, time);
}
#endif
