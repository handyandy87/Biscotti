/*
 * entropy.c's health checks on the Mac, fed durations in place of the timed loop: drawn from the
 * histograms entropytest measured on each core of an idle console, from a source at exactly the
 * 1.18 bits the cutoffs are set for, and from sources the checks do and don't catch.
 */

#include "wiiucompat.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

static int failures;

#define CHECK(condition, ...)                          \
    do {                                               \
        if (!(condition)) {                            \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
            fprintf(stderr, __VA_ARGS__);              \
            fputc('\n', stderr);                       \
            ++failures;                                \
        }                                              \
    } while (0)

struct bar {
    uint16_t value;
    uint32_t count;
};

// entropytest's timeloop-coreN.bin, 1,048,576 durations each: every duration seen 64 times or more,
// then the rest as one value, 9999.
static const struct bar quietCore0[] = {
    { 32, 69 }, { 33, 3358 }, { 34, 49418 }, { 35, 251996 }, { 36, 428753 }, { 37, 219030 }, { 38, 29002 },
    { 39, 1273 }, { 40, 322 }, { 41, 1143 }, { 42, 6738 }, { 43, 19313 }, { 44, 20713 }, { 45, 7865 }, { 46, 1699 },
    { 47, 803 }, { 48, 421 }, { 49, 276 }, { 50, 243 }, { 51, 228 }, { 52, 225 }, { 53, 280 }, { 54, 310 },
    { 55, 353 }, { 56, 410 }, { 57, 480 }, { 58, 535 }, { 59, 544 }, { 60, 555 }, { 61, 530 }, { 62, 429 },
    { 63, 346 }, { 64, 217 }, { 65, 162 }, { 66, 146 }, { 67, 87 }, { 68, 65 }, { 9999, 239 },
};
static const struct bar quietCore1[] = {
    { 36, 1044 }, { 37, 11037 }, { 38, 64355 }, { 39, 200561 }, { 40, 329029 }, { 41, 275569 }, { 42, 109160 },
    { 43, 18983 }, { 44, 1422 }, { 45, 1056 }, { 46, 3950 }, { 47, 8600 }, { 48, 10795 }, { 49, 7222 },
    { 50, 2535 }, { 51, 633 }, { 52, 225 }, { 53, 149 }, { 54, 93 }, { 55, 97 }, { 56, 96 }, { 57, 119 },
    { 58, 109 }, { 59, 108 }, { 60, 104 }, { 61, 93 }, { 62, 100 }, { 63, 96 }, { 64, 86 }, { 65, 79 }, { 368, 69 },
    { 9999, 1002 },
};
static const struct bar quietCore2[] = {
    { 32, 83 }, { 33, 3470 }, { 34, 53037 }, { 35, 269312 }, { 36, 453171 }, { 37, 226749 }, { 38, 27675 },
    { 39, 1030 }, { 40, 173 }, { 41, 256 }, { 42, 1228 }, { 43, 3488 }, { 44, 3778 }, { 45, 1557 }, { 46, 456 },
    { 47, 197 }, { 48, 105 }, { 52, 75 }, { 53, 84 }, { 54, 87 }, { 55, 138 }, { 56, 144 }, { 57, 199 },
    { 58, 214 }, { 59, 240 }, { 60, 248 }, { 61, 197 }, { 62, 171 }, { 63, 179 }, { 64, 110 }, { 65, 78 },
    { 9999, 647 },
};

// xorshift64*, so every run draws the same durations.
static uint64_t rng = 0x9e3779b97f4a7c15ull;

static uint32_t next32(void)
{
    rng ^= rng >> 12;
    rng ^= rng << 25;
    rng ^= rng >> 27;
    return (uint32_t)((rng * 0x2545f4914f6cdd1dull) >> 32);
}

static const struct bar* bars;
static size_t barCount;

static uint32_t fromHistogram(uint32_t seed)
{
    (void)seed;
    uint32_t pick = next32() % 1048576;
    for (size_t i = 0; i < barCount; ++i) {
        if (pick < bars[i].count)
            return bars[i].value;
        pick -= bars[i].count;
    }
    return bars[barCount - 1].value;
}

// The commonest value at 2^-1.18, the rest spread over 64 others.
static uint32_t atCutoffs(uint32_t seed)
{
    (void)seed;
    uint32_t pick = next32();
    return pick < (uint32_t)(0.44135 * 4294967296.0) ? 36 : 40 + pick % 64;
}

static uint32_t constant(uint32_t seed)
{
    (void)seed;
    return 36;
}

static uint32_t mostlyOne(uint32_t seed)
{
    (void)seed;
    return next32() < 3u << 30 ? 36 : 37;
}

static uint32_t step;

static uint32_t alternating(uint32_t seed)
{
    (void)seed;
    return 36 + (step++ & 1);
}

static uint32_t period3(uint32_t seed)
{
    (void)seed;
    return 36 + step++ % 3;
}

// Takes bytes in 32-byte calls, the way OpenSSL asks, and returns how many calls failed.
static uint32_t take(uint32_t (*sample)(uint32_t), uint32_t calls, struct wiiu_entropy_counts* counts)
{
    wiiu_entropy_reset();
    uint32_t failed = 0;
    for (uint32_t i = 0; i < calls; ++i) {
        uint8_t bytes[32];
        if (wiiu_entropy_fill(bytes, sizeof(bytes), sample, i))
            ++failed;
    }
    wiiu_entropy_get_counts(counts);
    return failed;
}

static void report(const char* name, const struct wiiu_entropy_counts* counts)
{
    printf("%-10s %9lu rounds, %5lu calls failed, %4lu repetition and %4lu proportion trips, %5lu bytes retried\n", name,
        (unsigned long)counts->rounds, (unsigned long)counts->failed_calls, (unsigned long)counts->repetition_trips,
        (unsigned long)counts->proportion_trips, (unsigned long)counts->retried_bytes);
}

int main(void)
{
    struct wiiu_entropy_counts counts;

    // An idle console's cores, 4,194,304 durations each: nothing fails, and a trip or two at most.
    const struct bar* const quiet[] = { quietCore0, quietCore1, quietCore2 };
    const size_t quietBars[] = { sizeof(quietCore0) / sizeof(*quietCore0), sizeof(quietCore1) / sizeof(*quietCore1),
        sizeof(quietCore2) / sizeof(*quietCore2) };
    for (int core = 0; core < 3; ++core) {
        bars = quiet[core];
        barCount = quietBars[core];
        uint32_t failed = take(fromHistogram, 2048, &counts);
        char name[16];
        snprintf(name, sizeof(name), "core %d", core);
        report(name, &counts);
        CHECK(!failed, "%s: %lu calls failed", name, (unsigned long)failed);
        CHECK(counts.repetition_trips + counts.proportion_trips <= 8, "%s: %lu trips", name,
            (unsigned long)(counts.repetition_trips + counts.proportion_trips));
    }

    // At exactly the entropy the cutoffs are for, each check trips at most about once in 2^20 tries,
    // a try being a duration for the repetition check and a window for the proportion check. 2^24
    // durations: 16 repetition trips at most, and next to no proportion trips.
    uint32_t failed = take(atCutoffs, 8192, &counts);
    report("1.18 bits", &counts);
    CHECK(!failed, "1.18 bits: %lu calls failed", (unsigned long)failed);
    CHECK(counts.repetition_trips >= 1 && counts.repetition_trips <= 48, "1.18 bits: %lu repetition trips, 16 at most expected",
        (unsigned long)counts.repetition_trips);
    CHECK(counts.proportion_trips <= 2, "1.18 bits: %lu proportion trips, about 0.03 expected",
        (unsigned long)counts.proportion_trips);

    // A duration that never changes: the first call gives up after 9 bytes, 576 rounds, and hands
    // out nothing.
    wiiu_entropy_reset();
    uint8_t bytes[32];
    memset(bytes, 0xa5, sizeof(bytes));
    errno = 0;
    int result = wiiu_entropy_fill(bytes, sizeof(bytes), constant, 1);
    wiiu_entropy_get_counts(&counts);
    report("constant", &counts);
    CHECK(result == -1 && errno == EIO, "constant: returned %d, errno %d", result, errno);
    CHECK(counts.rounds == 9 * 64, "constant: %lu rounds", (unsigned long)counts.rounds);
    CHECK(counts.repetition_trips > 0 && counts.proportion_trips > 0, "constant: %lu repetition and %lu proportion trips",
        (unsigned long)counts.repetition_trips, (unsigned long)counts.proportion_trips);
    uint8_t zeros[sizeof(bytes)] = { 0 };
    CHECK(!memcmp(bytes, zeros, sizeof(bytes)), "constant: bytes handed out");

    // The jitter going away and coming back: the call in between fails, the ones either side don't.
    wiiu_entropy_reset();
    bars = quietCore2;
    barCount = sizeof(quietCore2) / sizeof(*quietCore2);
    int before = wiiu_entropy_fill(bytes, sizeof(bytes), fromHistogram, 2);
    int during = wiiu_entropy_fill(bytes, sizeof(bytes), constant, 3);
    int after = wiiu_entropy_fill(bytes, sizeof(bytes), fromHistogram, 4);
    CHECK(!before && during == -1 && !after, "collapse: %d %d %d", before, during, after);

    // One value three times in four, 0.42 bits: both checks notice.
    take(mostlyOne, 256, &counts);
    report("3 in 4", &counts);
    CHECK(counts.repetition_trips > 0 && counts.proportion_trips > 0, "3 in 4: %lu repetition and %lu proportion trips",
        (unsigned long)counts.repetition_trips, (unsigned long)counts.proportion_trips);

    // What the checks aren't for: a source stuck in a short cycle never repeats one value enough.
    step = 0;
    take(alternating, 256, &counts);
    report("alternate", &counts);
    CHECK(!counts.repetition_trips && !counts.proportion_trips, "alternating tripped");
    step = 0;
    take(period3, 256, &counts);
    report("period 3", &counts);
    CHECK(!counts.repetition_trips && !counts.proportion_trips, "period 3 tripped");

    if (failures) {
        fprintf(stderr, "%d failed\n", failures);
        return 1;
    }
    printf("entropy-test: all passed\n");
    return 0;
}
