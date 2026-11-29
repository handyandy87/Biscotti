// zonetest <icudt70l.dat>: WEBKIT_IANA_TIME_ZONE's ICU lookup and the offsets Date and Intl take
// from ICU, run against an ICU data package the way the engine loads it. Then it compares ICU's
// rules for 2026 with clockzones.c's, which come from a newer tzdata, and lists where they differ.
// Exits 1 if a lookup or offset check fails; the differences are only listed.
#include "JavaScriptZone.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unicode/udata.h>
#include <unicode/uenum.h>

extern "C" {
#include "wiiucompat.h"
}

static int failures;

#define CHECK(condition, ...)              \
    do {                                   \
        if (!(condition)) {                \
            printf("FAIL ");               \
            printf(__VA_ARGS__);           \
            printf("\n");                  \
            ++failures;                    \
        }                                  \
    } while (0)

static double utc(int year, int month, int day, int hour, int minute)
{
    UErrorCode error = U_ZERO_ERROR;
    static const UChar gmt[] = { 'E', 't', 'c', '/', 'U', 'T', 'C' };
    UCalendar* calendar = ucal_open(gmt, 7, "", UCAL_GREGORIAN, &error);
    ucal_setDateTime(calendar, year, month - 1, day, hour, minute, 0, &error);
    double ms = ucal_getMillis(calendar, &error);
    ucal_close(calendar);
    return ms;
}

static void expectId(const char* id, const char* canonical)
{
    char got[64] = "x";
    int minutes = 12345;
    bool ok = Biscotti::javaScriptZoneLookup(id, 0, got, sizeof(got), &minutes);
    if (!canonical)
        CHECK(!ok, "%s taken as %s", id, got);
    else
        CHECK(ok && !strcmp(got, canonical), "%s gave %s, wanted %s", id, ok ? got : "nothing", canonical);
}

static void expectOffset(const char* id, double ms, int minutes, const char* what)
{
    char got[64];
    int offset = 12345;
    bool ok = Biscotti::javaScriptZoneLookup(id, ms, got, sizeof(got), &offset);
    CHECK(ok && offset == minutes, "%s %s: %d min, wanted %d", id, what, ok ? offset : 12345, minutes);
}

// ICU's offset for id at ms, for the comparison.
static int icuOffset(const char* id, double ms)
{
    char canonical[128];
    int minutes = 0;
    if (!Biscotti::javaScriptZoneLookup(id, ms, canonical, sizeof(canonical), &minutes))
        return 12345;
    return minutes;
}

int main(int argc, char** argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: zonetest icudt70l.dat\n");
        return 2;
    }
    FILE* file = fopen(argv[1], "rb");
    if (!file) {
        perror(argv[1]);
        return 2;
    }
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    fseek(file, 0, SEEK_SET);
    void* data = malloc(size);
    if (fread(data, 1, size, file) != static_cast<size_t>(size))
        return 2;
    fclose(file);
    UErrorCode error = U_ZERO_ERROR;
    udata_setCommonData(data, &error);
    if (U_FAILURE(error))
        return 2;
    error = U_ZERO_ERROR;
    const char* version = ucal_getTZDataVersion(&error);
    printf("zonetest: ICU %s, tzdata %s, clockzones.c has %u zones\n", U_ICU_VERSION, version, wiiu_clock_zone_count);

    expectId("America/Chicago", "America/Chicago");
    expectId("US/Central", "America/Chicago");
    expectId("UTC", "Etc/UTC");
    expectId("Australia/Sydney", "Australia/Sydney");
    expectId("Etc/GMT+5", "Etc/GMT+5");
    expectId("Mars/Olympus", nullptr);
    expectId("GMT-05:00", nullptr);
    expectId("", nullptr);
    expectId(nullptr, nullptr);
    expectId("America/Chic\xc3\xa1go", nullptr);
    char longId[200];
    memset(longId, 'A', sizeof(longId) - 1);
    longId[sizeof(longId) - 1] = 0;
    expectId(longId, nullptr);
    char tiny[8];
    int ignored;
    CHECK(!Biscotti::javaScriptZoneLookup("America/Chicago", 0, tiny, sizeof(tiny), &ignored), "lookup overran a small buffer");

    double january = utc(2026, 1, 15, 12, 0);
    double july = utc(2026, 7, 15, 12, 0);
    struct Row {
        const char* id;
        int winter;
        int summer;
    } rows[] = {
        { "America/Chicago", -360, -300 },
        { "America/New_York", -300, -240 },
        { "Europe/Berlin", 60, 120 },
        { "Australia/Sydney", 660, 600 },
        { "America/Sao_Paulo", -180, -180 },
        { "Asia/Kolkata", 330, 330 },
        { "Asia/Tokyo", 540, 540 },
        { "Etc/UTC", 0, 0 },
    };
    for (const Row& row : rows) {
        expectOffset(row.id, january, row.winter, "2026-01-15");
        expectOffset(row.id, july, row.summer, "2026-07-15");
    }
    expectOffset("America/Chicago", utc(2026, 3, 8, 7, 59), -360, "before spring forward");
    expectOffset("America/Chicago", utc(2026, 3, 8, 8, 0), -300, "after spring forward");
    expectOffset("America/Chicago", utc(2026, 11, 1, 6, 59), -300, "before fall back");
    expectOffset("America/Chicago", utc(2026, 11, 1, 7, 0), -360, "after fall back");
    expectOffset("Australia/Sydney", utc(2026, 4, 4, 15, 59), 660, "before April change");
    expectOffset("Australia/Sydney", utc(2026, 4, 4, 16, 0), 600, "after April change");
    expectOffset("Australia/Sydney", utc(2026, 10, 3, 15, 59), 600, "before October change");
    expectOffset("Australia/Sydney", utc(2026, 10, 3, 16, 0), 660, "after October change");
    expectOffset("America/Chicago", utc(2010, 1, 15, 12, 0), -360, "2010-01-15");

    // Each zone in clockzones.c, on the 1st and 15th of every month of 2026 at 12:00 UTC.
    unsigned differ = 0;
    for (unsigned i = 0; i < wiiu_clock_zone_count; ++i) {
        const wiiu_clock_zone& zone = wiiu_clock_zones[i];
        int days = 0;
        int firstIcu = 0;
        int firstClock = 0;
        char first[16] = "";
        for (int month = 1; month <= 12; ++month) {
            for (int day : { 1, 15 }) {
                double ms = utc(2026, month, day, 12, 0);
                int64_t seconds = static_cast<int64_t>(ms / 1000);
                int clock = wiiu_clock_rule_offset(zone.rule, seconds + zone.rule->standard * 60);
                clock = wiiu_clock_rule_offset(zone.rule, seconds + clock * 60);
                int icu = icuOffset(zone.id, ms);
                if (icu == clock)
                    continue;
                if (!days++) {
                    snprintf(first, sizeof(first), "2026-%02d-%02d", month, day);
                    firstIcu = icu;
                    firstClock = clock;
                }
            }
        }
        if (days) {
            ++differ;
            if (firstIcu == 12345)
                printf("differs %s: ICU doesn't know it, clock %d\n", zone.id, firstClock);
            else
                printf("differs %s: %d of 24 days, first %s ICU %d clock %d\n", zone.id, days, first, firstIcu, firstClock);
        }
    }
    printf("zonetest: %u of %u daylight saving zones differ in 2026\n", differ, wiiu_clock_zone_count);

    // ICU's zones that change offset in 2026 where clockzones.c has no rule.
    unsigned extra = 0;
    error = U_ZERO_ERROR;
    UEnumeration* ids = ucal_openTimeZoneIDEnumeration(UCAL_ZONE_TYPE_CANONICAL_LOCATION, nullptr, nullptr, &error);
    for (const char* id; ids && (id = uenum_next(ids, nullptr, &error));) {
        if (wiiu_clock_zone_rule(id))
            continue;
        int winter = icuOffset(id, january);
        int summer = icuOffset(id, july);
        if (winter == summer)
            continue;
        ++extra;
        printf("ICU only %s: %d in January, %d in July\n", id, winter, summer);
    }
    uenum_close(ids);
    printf("zonetest: %u zones have daylight saving in ICU and no rule in clockzones.c\n", extra);

    if (failures) {
        printf("zonetest: %d failed\n", failures);
        return 1;
    }
    printf("zonetest: all passed\n");
    return 0;
}
