/*
 * sdwrite.c on the Mac, with the writer thread running: jobs for one path run in the order they're
 * asked for. A failed save's retry gives way to a later remove, and a call, remove or save that
 * can't get memory still runs after the jobs asked for before it, a call past the spare jobs too. sdwrite.c is built with
 * sdwrite-failalloc.h in front, so this file decides when calloc and posix_memalign fail.
 */

#include "wiiucompat.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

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

static atomic_int failCalloc;
static atomic_int failMemalign;

void* failalloc_calloc(size_t count, size_t size)
{
    return atomic_load(&failCalloc) ? NULL : calloc(count, size);
}

int failalloc_posix_memalign(void** memory, size_t alignment, size_t size)
{
    return atomic_load(&failMemalign) ? 12 : posix_memalign(memory, alignment, size);
}

static char directory[256];

static void pathFor(char* out, size_t size, const char* name)
{
    snprintf(out, size, "%s/%s", directory, name);
}

static int exists(const char* path)
{
    struct stat info;
    return !stat(path, &info);
}

static int holds(const char* path, const char* text)
{
    char buffer[64] = { 0 };
    FILE* file = fopen(path, "rb");
    if (!file)
        return 0;
    size_t length = fread(buffer, 1, sizeof(buffer) - 1, file);
    fclose(file);
    return length == strlen(text) && !memcmp(buffer, text, length);
}

static void writeFile(const char* path, const char* text)
{
    FILE* file = fopen(path, "wb");
    if (file) {
        fputs(text, file);
        fclose(file);
    }
}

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

static char laterFolder[512];
static char laterPath[600];

static void makeLaterFolder(void* unused)
{
    (void)unused;
    mkdir(laterFolder, 0777);
}

static void removeWhileSaving(void)
{
    wiiu_save_file_step_hook(NULL);
    wiiu_writer_remove(laterPath);
    mkdir(laterFolder, 0777);
}

// A save that fails, then a remove of the same path: the retry is dropped, so the file stays gone.
static void testFailedSaveThenRemove(void)
{
    pathFor(laterFolder, sizeof(laterFolder), "later");
    snprintf(laterPath, sizeof(laterPath), "%s/file.txt", laterFolder);
    wiiu_writer_flush();
    // The remove later in the same pass.
    wiiu_writer_save(laterPath, "old", 3);
    wiiu_writer_call(makeLaterFolder, NULL);
    wiiu_writer_remove(laterPath);
    wiiu_writer_flush();
    wiiu_writer_flush();
    CHECK(!exists(laterPath), "a failed save came back after a remove later in its pass");

    // The remove joins the queue while the save runs.
    unlink(laterPath);
    rmdir(laterFolder);
    wiiu_save_file_step_hook(removeWhileSaving);
    wiiu_writer_save(laterPath, "old", 3);
    wiiu_writer_flush();
    wiiu_writer_flush();
    wiiu_save_file_step_hook(NULL);
    CHECK(!exists(laterPath), "a failed save came back after a remove queued while it ran");
    printf("failed save then remove: no retry, the file stays gone\n");
}

// A remove queued, then a save with no memory for its copy: the save is the last word.
static void testSaveWithoutMemory(void)
{
    char path[512];
    pathFor(path, sizeof(path), "save.txt");
    writeFile(path, "old");
    wiiu_writer_flush();
    wiiu_writer_remove(path);
    atomic_store(&failMemalign, 1);
    wiiu_writer_save(path, "new", 3);
    atomic_store(&failMemalign, 0);
    wiiu_writer_flush();
    CHECK(holds(path, "new"), "an earlier remove ran after a save with no memory");
    printf("save with no memory: saved after the remove asked for before it\n");
}

// A save queued, then a remove with no memory for its job, more times than there are spare jobs.
static void testRemoveWithoutMemory(void)
{
    char path[512];
    pathFor(path, sizeof(path), "remove.txt");
    for (int i = 0; i < 6; ++i) {
        wiiu_writer_flush();
        wiiu_writer_save(path, "x", 1);
        atomic_store(&failCalloc, 1);
        wiiu_writer_remove(path);
        atomic_store(&failCalloc, 0);
        wiiu_writer_flush();
        CHECK(!exists(path), "an earlier save ran after a remove with no memory, round %d", i);
    }
    printf("remove with no memory: queued on a spare job after the save, 6 rounds\n");
}

static char order[16];
static atomic_int orderLength;
static pthread_t mainThread;
static atomic_int onMain;

static void remember(void* context)
{
    order[atomic_fetch_add(&orderLength, 1)] = *(const char*)context;
    if (pthread_equal(pthread_self(), mainThread))
        atomic_store(&onMain, 1);
}

// A call with no memory for its job runs on the writer, after the call asked for before it.
static void testCallWithoutMemory(void)
{
    static const char a = 'a', b = 'b';
    mainThread = pthread_self();
    wiiu_writer_flush();
    wiiu_writer_call_as("first", remember, (void*)&a);
    atomic_store(&failCalloc, 1);
    wiiu_writer_call_as("second", remember, (void*)&b);
    atomic_store(&failCalloc, 0);
    wiiu_writer_flush();
    CHECK(atomic_load(&orderLength) == 2 && !memcmp(order, "ab", 2), "calls ran as %.*s", atomic_load(&orderLength), order);
    CHECK(!atomic_load(&onMain), "a call with no memory ran on the caller");
    printf("call with no memory: on the writer, in order\n");
}

static atomic_int held;
static atomic_int letGo;

static void hold(void* unused)
{
    (void)unused;
    atomic_store(&held, 1);
    while (!atomic_load(&letGo))
        sleepMs(1);
}

// A save with no memory while a pass is stuck: dropped and counted, not written past the writer.
static void testSaveWithoutMemoryWhileBusy(void)
{
    char path[512];
    pathFor(path, sizeof(path), "busy.txt");
    wiiu_writer_call_as("hold", hold, NULL);
    wiiu_writer_nudge();
    for (int i = 0; i < 2000 && !atomic_load(&held); ++i)
        sleepMs(1);
    CHECK(atomic_load(&held), "the hold job never started");
    unsigned before = wiiu_sd_failures(NULL, NULL, NULL, NULL);
    uint64_t start = nowMs();
    atomic_store(&failMemalign, 1);
    wiiu_writer_save(path, "new", 3);
    atomic_store(&failMemalign, 0);
    uint64_t took = nowMs() - start;
    CHECK(!exists(path), "a save with no memory went past a running pass");
    CHECK(wiiu_sd_failures(NULL, NULL, NULL, NULL) == before + 1, "the dropped save wasn't counted");
    CHECK(took >= 200 && took < 2000, "the save waited %llu ms for the pass", (unsigned long long)took);
    atomic_store(&letGo, 1);
    wiiu_writer_flush();
    printf("save with no memory during a pass: dropped after %llu ms and counted\n", (unsigned long long)took);
}

static void* letGoLater(void* unused)
{
    (void)unused;
    sleepMs(200);
    atomic_store(&letGo, 1);
    return NULL;
}

// Calls with no memory for their jobs, one more than there are spare jobs, while a pass is stuck: the
// last one waits for a spare job instead of running on the caller beside the pass.
static void testCallsWithoutMemoryOrSpare(void)
{
    static const char letters[] = "abcde";
    atomic_store(&held, 0);
    atomic_store(&letGo, 0);
    atomic_store(&orderLength, 0);
    atomic_store(&onMain, 0);
    mainThread = pthread_self();
    wiiu_writer_flush();
    wiiu_writer_call_as("hold", hold, NULL);
    wiiu_writer_nudge();
    for (int i = 0; i < 2000 && !atomic_load(&held); ++i)
        sleepMs(1);
    CHECK(atomic_load(&held), "the hold job never started");
    pthread_t helper;
    pthread_create(&helper, NULL, letGoLater, NULL);
    atomic_store(&failCalloc, 1);
    for (int i = 0; i < 5; ++i)
        wiiu_writer_call_as("letter", remember, (void*)&letters[i]);
    atomic_store(&failCalloc, 0);
    pthread_join(helper, NULL);
    wiiu_writer_flush();
    CHECK(atomic_load(&orderLength) == 5 && !memcmp(order, letters, 5), "calls ran as %.*s", atomic_load(&orderLength), order);
    CHECK(!atomic_load(&onMain), "a call with no spare job ran on the caller beside a pass");
    printf("calls with no memory past the spare jobs: waited for one, on the writer, in order\n");
}

static int never(void)
{
    return 1;
}

static void* letGoMuchLater(void* unused)
{
    (void)unused;
    sleepMs(2000);
    atomic_store(&letGo, 1);
    return NULL;
}

// The same from a thread that must never wait on the writer: the call past the spare jobs runs on
// the caller at once, while the pass is still stuck.
static void testCallsWithoutMemoryOnNoWaitThread(void)
{
    static const char letters[] = "abcde";
    atomic_store(&held, 0);
    atomic_store(&letGo, 0);
    atomic_store(&orderLength, 0);
    atomic_store(&onMain, 0);
    mainThread = pthread_self();
    wiiu_writer_flush();
    wiiu_writer_call_as("hold", hold, NULL);
    wiiu_writer_nudge();
    for (int i = 0; i < 2000 && !atomic_load(&held); ++i)
        sleepMs(1);
    CHECK(atomic_load(&held), "the hold job never started");
    pthread_t helper;
    pthread_create(&helper, NULL, letGoMuchLater, NULL);
    wiiu_writer_no_wait_check(never);
    uint64_t start = nowMs();
    atomic_store(&failCalloc, 1);
    for (int i = 0; i < 5; ++i)
        wiiu_writer_call_as("letter", remember, (void*)&letters[i]);
    atomic_store(&failCalloc, 0);
    uint64_t took = nowMs() - start;
    wiiu_writer_no_wait_check(NULL);
    CHECK(took < 1000, "a thread that never waits waited %llu ms for a spare job", (unsigned long long)took);
    CHECK(atomic_load(&onMain), "the call past the spare jobs didn't run on the caller");
    pthread_join(helper, NULL);
    wiiu_writer_flush();
    CHECK(atomic_load(&orderLength) == 5, "%d of 5 calls ran", atomic_load(&orderLength));
    printf("calls with no memory past the spare jobs on a thread that never waits: ran here after %llu ms\n",
        (unsigned long long)took);
}

int main(void)
{
    snprintf(directory, sizeof(directory), "%s/sdwrite-order-test-XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    if (!mkdtemp(directory)) {
        perror("mkdtemp");
        return 1;
    }
    wiiu_writer_start();
    testFailedSaveThenRemove();
    testSaveWithoutMemory();
    testRemoveWithoutMemory();
    testCallWithoutMemory();
    testSaveWithoutMemoryWhileBusy();
    testCallsWithoutMemoryOrSpare();
    testCallsWithoutMemoryOnNoWaitThread();
    wiiu_writer_stop();
    char command[600];
    snprintf(command, sizeof(command), "rm -rf '%s'", directory);
    if (system(command))
        fprintf(stderr, "couldn't remove %s\n", directory);
    if (failures) {
        fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    printf("sdwrite-order-test passed\n");
    return 0;
}
