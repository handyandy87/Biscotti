/*
 * sdwrite.c's droppable jobs: with the writer held on a job, wiiu_writer_drop_cache takes the
 * droppable ones out of the queue and keeps the rest in order, a droppable job asked for after it is
 * refused so its caller can free it, and the writer runs only what was kept. Its own process, since
 * the drop is for the rest of the run.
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
static atomic_int keptRan;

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

static void kept(void* unused)
{
    (void)unused;
    atomic_fetch_add(&keptRan, 1);
}

int main(void)
{
    wiiu_writer_start();
    wiiu_writer_call_as("hold", hold, NULL);
    for (int i = 0; i < 2000 && !atomic_load(&held); ++i)
        sleepMs(1);
    CHECK(atomic_load(&held), "the holding job never started");
    for (int i = 0; i < 3; ++i)
        CHECK(wiiu_writer_call_droppable("cache", droppable, NULL), "a droppable job was refused before the drop");
    wiiu_writer_call_as("kept", kept, NULL);
    wiiu_writer_call_as("kept", kept, NULL);
    unsigned dropped = wiiu_writer_drop_cache();
    CHECK(dropped == 3, "%u dropped", dropped);
    CHECK(!wiiu_writer_call_droppable("cache", droppable, NULL), "a droppable job was accepted after the drop");
    CHECK(wiiu_writer_drop_cache() == 0, "a second drop found jobs");
    atomic_store(&letGo, 1);
    CHECK(wiiu_writer_flush_for(2000), "the flush didn't finish");
    CHECK(atomic_load(&droppableRan) == 0, "%d dropped jobs ran", atomic_load(&droppableRan));
    CHECK(atomic_load(&keptRan) == 2, "%d kept jobs ran", atomic_load(&keptRan));
    CHECK(wiiu_writer_stop_for(1000), "the stop gave up");

    if (failures) {
        fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    printf("sdwrite-drop-test passed\n");
    return 0;
}
