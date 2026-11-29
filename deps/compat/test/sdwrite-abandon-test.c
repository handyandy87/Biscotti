/*
 * sdwrite.c's stop when the thread is still on a job at its bound. The stop gives up, the droppable
 * jobs never run, and once the job ends the thread starts none of what was queued behind it: those
 * stay queued, so nothing runs on it while the process comes apart. The next stop, on the caller's
 * thread, runs what was left. Its own process, since the writer is left running in the middle.
 */

#include "wiiucompat.h"

#include <stdatomic.h>
#include <stdio.h>
#include <time.h>

static int failures;

#define CHECK(condition, ...)                                  \
    do {                                                       \
        if (!(condition)) {                                    \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
            fprintf(stderr, __VA_ARGS__);                      \
            fputc('\n', stderr);                               \
            ++failures;                                        \
        }                                                      \
    } while (0)

static atomic_int held;
static atomic_int letGo;
static atomic_int droppableRan;
static atomic_int behindRan;

static void sleepMs(unsigned ms)
{
    struct timespec wait = { ms / 1000, (long)(ms % 1000) * 1000000 };
    nanosleep(&wait, NULL);
}

static void hold(void* unused)
{
    (void)unused;
    atomic_store(&held, 1);
    while (!atomic_load(&letGo))
        sleepMs(1);
}

static void droppable(void* unused)
{
    (void)unused;
    atomic_fetch_add(&droppableRan, 1);
}

static void behind(void* unused)
{
    (void)unused;
    atomic_fetch_add(&behindRan, 1);
}

int main(void)
{
    wiiu_writer_start();
    wiiu_writer_call_as("hold", hold, NULL);
    for (int i = 0; i < 2000 && !atomic_load(&held); ++i)
        sleepMs(1);
    CHECK(atomic_load(&held), "the holding job never started");
    wiiu_writer_call_droppable("cache", droppable, NULL);
    wiiu_writer_call_droppable("cache", droppable, NULL);
    wiiu_writer_call_as("behind", behind, NULL);
    CHECK(!wiiu_writer_stop_for(100), "the stop says the thread ended");
    atomic_store(&letGo, 1);
    for (int i = 0; i < 2000 && wiiu_writer_busy(); ++i)
        sleepMs(1);
    sleepMs(200);
    CHECK(atomic_load(&behindRan) == 0, "the thread ran a job queued behind the one it gave up on");
    CHECK(atomic_load(&droppableRan) == 0, "%d droppable jobs ran", atomic_load(&droppableRan));
    CHECK(wiiu_writer_stop_for(1000), "the second stop gave up");
    CHECK(atomic_load(&behindRan) == 1, "the stop on this thread ran %d of the queued job", atomic_load(&behindRan));
    CHECK(atomic_load(&droppableRan) == 0, "%d droppable jobs ran in the second stop", atomic_load(&droppableRan));

    if (failures) {
        fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    printf("sdwrite-abandon-test passed\n");
    return 0;
}
