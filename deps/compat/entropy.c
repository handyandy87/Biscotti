/*
 * getentropy, which OpenSSL seeds its DRBG from and WTF's random device reads. newlib's own calls a
 * syscall wut doesn't provide, and since libc comes after this library in the link, this one has
 * to be getentropy itself. OpenSSL only refers to it weakly, which pulls nothing out of an archive,
 * so every app that links libcrypto asks the linker for it with -Wl,--require-defined=getentropy.
 *
 * Cafe OS gives an app no entropy source, so this times short loops of scattered memory writes
 * against the time base: cache misses, the other cores' bus traffic and interrupts make the
 * durations jitter, and every output byte folds 64 of them. NIST's SP 800-90B
 * assessment of entropytest's samples gave at least 0.53 bits per duration on every core, which
 * puts about 34 bits into each byte handed out, 4.2 times the 8 OpenSSL counts on.
 *
 * Two running checks on the raw durations catch the jitter going away, with cutoffs set for the
 * most common duration's share, 2^-1.18 or 44%, and a false alarm once in 2^20 tries: the same
 * duration 18 times in a row, or the first duration of a window of 512 turning up 281 times in
 * it. A failed check starts the byte over, and a run of them makes getentropy fail with EIO
 * rather than hand out what it has. The first time that happens it says so in the log, with the
 * checks' counts.
 */

#include "wiiucompat.h"

#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

#ifdef __WIIU__
#include <coreinit/core.h>
#include <coreinit/debug.h>
#include <coreinit/time.h>
#include <sys/lock.h>
#define REPORT OSReport
#define CORE ((int)OSGetCoreId())
#else
#include <stdio.h>
#define REPORT(...) fprintf(stderr, __VA_ARGS__)
#define CORE (-1)
#endif

#define REPETITION_CUTOFF 18
#define PROPORTION_WINDOW 512
#define PROPORTION_CUTOFF 281
// Bytes in a row that may fail a check before getentropy gives up.
#define FAILURES_ALLOWED 8
#define ROUNDS_PER_BYTE 64
#define REPETITION_FAILED 1
#define PROPORTION_FAILED 2

// The checks' state carries over from call to call, and callers on other threads share it. The
// lock is newlib's, which wut sets up the first time it's taken, so it works from any constructor.
#ifdef __WIIU__
__LOCK_INIT(static, lock);
#define LOCK() __lock_acquire(lock)
#define UNLOCK() __lock_release(lock)

// OpenSSL keeps per-thread state in pthread keys. devkitPro's pthread_key_create hands off to the
// __syscall_tls_* hooks in threadkeys.c, and libsysbase, which asks for them, comes after this
// archive in the link, so nothing pulls them in unless something else names them: every key then
// fails, OPENSSL_init_crypto fails and RAND_status stays 0. An app that links getentropy links
// OpenSSL, so this ties the hooks to it.
extern int __syscall_tls_create(uint32_t* key, void (*destructor)(void*));
__attribute__((used)) static int (*const keepThreadKeys)(uint32_t*, void (*)(void*)) = __syscall_tls_create;
#else
#define LOCK()
#define UNLOCK()
#endif
static uint32_t lastDuration;
static uint32_t repeats;
static uint32_t windowFirst;
static uint32_t windowMatches;
static uint32_t windowSeen;
static struct wiiu_entropy_counts counts;

// SP 800-90B's repetition count and adaptive proportion tests. Both start over after a failure.
// Returns 0 when both pass, or which one failed.
static int check(uint32_t duration)
{
    int failed = 0;
    if (duration == lastDuration && repeats) {
        if (++repeats >= REPETITION_CUTOFF) {
            failed |= REPETITION_FAILED;
            ++counts.repetition_trips;
            repeats = 0;
        }
    } else {
        lastDuration = duration;
        repeats = 1;
    }
    if (!windowSeen) {
        windowFirst = duration;
        windowMatches = 1;
        windowSeen = 1;
    } else {
        if (duration == windowFirst && ++windowMatches >= PROPORTION_CUTOFF) {
            failed |= PROPORTION_FAILED;
            ++counts.proportion_trips;
            windowSeen = 0;
        } else if (++windowSeen == PROPORTION_WINDOW)
            windowSeen = 0;
    }
    return failed;
}

// One line, the first time a call gives up: the core, the rounds it took, and each check's trips in
// the call and since the start.
static void reportGivingUp(uint32_t rounds, uint32_t repetitionTrips, uint32_t proportionTrips)
{
    REPORT("getentropy: gave up on core %d, %d bytes in a row failed a check, %lu rounds: %lu repetition and "
           "%lu proportion trips, %lu and %lu in %lu rounds since the start\n",
        CORE, FAILURES_ALLOWED + 1, (unsigned long)rounds, (unsigned long)repetitionTrips,
        (unsigned long)proportionTrips, (unsigned long)counts.repetition_trips, (unsigned long)counts.proportion_trips,
        (unsigned long)counts.rounds);
}

static int fill(uint8_t* bytes, size_t length, uint32_t (*sample)(uint32_t seed), uint64_t state)
{
    ++counts.calls;
    uint32_t repetitionTrips = counts.repetition_trips;
    uint32_t proportionTrips = counts.proportion_trips;
    int failures = 0;
    uint32_t rounds = 0;
    size_t i = 0;
    while (i < length) {
        int failed = 0;
        for (uint32_t round = 0; round < ROUNDS_PER_BYTE; ++round) {
            uint32_t duration = sample((uint32_t)state + round);
            failed |= check(duration);
            state ^= duration;
            // splitmix64's finalizer, so each duration's low bits reach the whole state.
            state = (state ^ (state >> 30)) * 0xbf58476d1ce4e5b9ull;
            state = (state ^ (state >> 27)) * 0x94d049bb133111ebull;
            state ^= state >> 31;
        }
        rounds += ROUNDS_PER_BYTE;
        counts.rounds += ROUNDS_PER_BYTE;
        if (failed) {
            ++counts.retried_bytes;
            if (++failures > FAILURES_ALLOWED) {
                if (!counts.failed_calls++)
                    reportGivingUp(rounds, counts.repetition_trips - repetitionTrips,
                        counts.proportion_trips - proportionTrips);
                memset(bytes, 0, length);
                return -1;
            }
            continue;
        }
        failures = 0;
        bytes[i++] = (uint8_t)state;
    }
    return 0;
}

int wiiu_entropy_fill(void* buffer, size_t length, uint32_t (*sample)(uint32_t seed), uint64_t seed)
{
    LOCK();
    int result = fill(buffer, length, sample, seed);
    UNLOCK();
    if (result)
        errno = EIO;
    return result;
}

void wiiu_entropy_get_counts(struct wiiu_entropy_counts* out)
{
    LOCK();
    *out = counts;
    UNLOCK();
}

void wiiu_entropy_reset(void)
{
    LOCK();
    repeats = 0;
    windowSeen = 0;
    memset(&counts, 0, sizeof(counts));
    UNLOCK();
}

#ifdef __WIIU__
// Twice the L1 data cache, so the writes miss it now and then.
static volatile uint8_t scratch[64 * 1024];

static uint32_t timeLoop(uint32_t seed)
{
    OSTick start = OSGetSystemTick();
    uint32_t index = seed;
    for (int i = 0; i < 64; ++i) {
        index = index * 1664525u + 1013904223u;
        scratch[index >> 16] += (uint8_t)index;
    }
    return (uint32_t)(OSGetSystemTick() - start);
}

int getentropy(void* buffer, size_t length)
{
    // getentropy's own limit, which callers loop around.
    if (length > 256) {
        errno = EIO;
        return -1;
    }
    return wiiu_entropy_fill(buffer, length, timeLoop, (uint64_t)OSGetTime());
}
#endif
