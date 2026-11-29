/*
 * sdwrite.c on the Mac with a writer that can't finish its pass: a job that holds the thread until
 * the test lets it go. The nudge returns at once, the bounded flush and stop give up at their
 * bounds, and once the job ends the stop goes through, starting no job queued after the thread ended
 * past its bound. Its own process, since the writer is left running in the middle.
 */

#include "wiiucompat.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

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

static atomic_int held;
static atomic_int letGo;

static uint64_t nowMs(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static void sleepMs(unsigned ms)
{
    struct timespec wait = { ms / 1000, (long)(ms % 1000) * 1000000 };
    nanosleep(&wait, NULL);
}

static void stuck(void* unused)
{
    (void)unused;
    atomic_store(&held, 1);
    while (!atomic_load(&letGo))
        sleepMs(1);
}

static atomic_int slowRan;

static void slow(void* unused)
{
    (void)unused;
    sleepMs(100);
    atomic_fetch_add(&slowRan, 1);
}

static atomic_int slowRanBefore = -1;

static void after(void* unused)
{
    (void)unused;
    atomic_store(&slowRanBefore, atomic_load(&slowRan));
}

int main(void)
{
    wiiu_writer_start();
    wiiu_writer_call_as("stuck", stuck, NULL);
    wiiu_writer_nudge();
    for (int i = 0; i < 2000 && !atomic_load(&held); ++i)
        sleepMs(1);
    CHECK(atomic_load(&held), "the stuck job never started");
    sleepMs(5);
    const char* busy = wiiu_writer_busy();
    CHECK(busy && !strcmp(busy, "stuck"), "busy with %s", busy ? busy : "nothing");
    CHECK(wiiu_writer_job_ms() >= 1, "job ms %u", wiiu_writer_job_ms());
    uint64_t started = 0, done = 0;
    wiiu_writer_passes(&started, &done);
    CHECK(started == done + 1, "passes started %llu done %llu", (unsigned long long)started, (unsigned long long)done);

    uint64_t start = nowMs();
    wiiu_writer_nudge();
    uint64_t took = nowMs() - start;
    CHECK(took < 20, "the nudge took %llu ms", (unsigned long long)took);

    start = nowMs();
    int flushed = wiiu_writer_flush_for(50);
    took = nowMs() - start;
    CHECK(!flushed, "the flush says it finished");
    CHECK(took >= 50 && took < 500, "the flush gave up after %llu ms", (unsigned long long)took);

    start = nowMs();
    int stopped = wiiu_writer_stop_for(100);
    took = nowMs() - start;
    CHECK(!stopped, "the stop says the thread ended");
    CHECK(took >= 100 && took < 1000, "the stop gave up after %llu ms", (unsigned long long)took);

    // Let go, and the thread finishes its pass and ends, since a stop is under way.
    atomic_store(&letGo, 1);
    for (int i = 0; i < 2000 && wiiu_writer_busy(); ++i)
        sleepMs(1);
    sleepMs(100);
    // Three slow jobs come in after the thread ended. The next stop starts none past its bound and
    // leaves the rest queued.
    for (int i = 0; i < 3; ++i)
        wiiu_writer_call_as("slow", slow, NULL);
    start = nowMs();
    stopped = wiiu_writer_stop_for(150);
    took = nowMs() - start;
    CHECK(stopped, "the stop after the job ended gave up");
    CHECK(took >= 150 && took < 280, "the stop with slow jobs left took %llu ms", (unsigned long long)took);
    CHECK(atomic_load(&slowRan) == 2, "%d slow jobs ran in the stop", atomic_load(&slowRan));
    CHECK(!wiiu_writer_flush_for(0), "a flush past its bound says it ran the last slow job");
    // A job asked for with the writer off runs at once, after the one left queued.
    wiiu_writer_call_as("after", after, NULL);
    CHECK(atomic_load(&slowRanBefore) == 3, "%d slow jobs ran before the next job", atomic_load(&slowRanBefore));
    CHECK(wiiu_writer_flush_for(10), "a flush with no thread didn't run");
    CHECK(!wiiu_writer_busy(), "still busy after the stop");

    if (failures) {
        fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    printf("sdwrite-stuck-test passed\n");
    return 0;
}
