/*
 * The SD card writer: one thread, on core 2, that does the file work nobody should wait for. fsync,
 * removes, whole-file saves, log writes and any other bulk work get handed to it, and it does them
 * in passes every WRITER_PASS_MS from the start of the last one, WRITER_BUSY_PASS_MS once
 * WRITER_LONG_QUEUE jobs wait, or WRITER_VIDEO_PASS_MS after the last one while video plays, in the
 * order they came in. A frame never waits on it.
 *
 * A save goes to path.new first and only replaces path once it's complete, since the card refuses
 * a rename over an existing file. wiiu_recover_file at startup finishes or undoes a save that was
 * cut off.
 *
 * Builds on the Mac too, with pthreads, for the test in compat/test.
 */

#include "wiiucompat.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#ifdef __WIIU__
#include <coreinit/condition.h>
#include <coreinit/debug.h>
#include <coreinit/event.h>
#include <coreinit/mutex.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <malloc.h>
#else
#include <pthread.h>
#include <time.h>
#endif

#define WRITER_PASS_MS 3000
#define WRITER_VIDEO_PASS_MS 15000
// With this many jobs queued and no video playing, the next pass comes this soon after the last.
#define WRITER_LONG_QUEUE 32
#define WRITER_BUSY_PASS_MS 500
// A pass that has run less than this takes the jobs that came in while it ran, too.
#define WRITER_PASS_TAKE_MORE_MS 250
// Job kinds the 10 s report counts apart. Past that many, the rest count as "other".
#define KINDS_MAX 8
#define WRITER_REPORT_MS 10000
// A job that takes this long gets a line of its own, with its file when it has one.
#define WRITER_SLOW_JOB_MS 1000
// What wiiu_writer_stop gives the thread to finish before it leaves it running.
#define WRITER_STOP_MS 3000
// How long a save or remove that couldn't be queued waits for a running pass to end.
#define WRITER_HERE_WAIT_MS 250
// What a log keeps in memory between passes. Past it, lines are dropped and counted.
#define LOG_LIMIT (1024 * 1024)
#define LOGS_MAX 8
// Chunks a save writes in, a multiple of 64 so each one is a single FSA call from an aligned buffer.
#define SAVE_CHUNK (64 * 1024)

#ifdef __WIIU__

typedef OSMutex Lock;
typedef OSCondition Condition;
static void lockInit(Lock* lock) { OSInitMutex(lock); }
static void lock(Lock* lock) { OSLockMutex(lock); }
static int tryLock(Lock* lock) { return OSTryLockMutex(lock); }
static void unlock(Lock* lock) { OSUnlockMutex(lock); }
static void conditionInit(Condition* condition) { OSInitCond(condition); }
static void conditionWait(Condition* condition, Lock* lock) { OSWaitCond(condition, lock); }
static void conditionWakeAll(Condition* condition) { OSSignalCond(condition); }
static uint64_t nowMs(void) { return OSTicksToMilliseconds(OSGetSystemTime()); }
static void sleepOneMs(void) { OSSleepTicks(OSMillisecondsToTicks(1)); }
static void* alignedAlloc(size_t size) { return memalign(64, size); }
#define report(...) OSReport(__VA_ARGS__)

#else

typedef pthread_mutex_t Lock;
typedef pthread_cond_t Condition;
static void lockInit(Lock* lock) { pthread_mutex_init(lock, NULL); }
static void lock(Lock* lock) { pthread_mutex_lock(lock); }
static int tryLock(Lock* lock) { return !pthread_mutex_trylock(lock); }
static void unlock(Lock* lock) { pthread_mutex_unlock(lock); }
static void conditionInit(Condition* condition) { pthread_cond_init(condition, NULL); }
static void conditionWait(Condition* condition, Lock* lock) { pthread_cond_wait(condition, lock); }
static void conditionWakeAll(Condition* condition) { pthread_cond_broadcast(condition); }
static uint64_t nowMs(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}
static void sleepOneMs(void)
{
    struct timespec oneMs = { 0, 1000000 };
    nanosleep(&oneMs, NULL);
}
static void* alignedAlloc(size_t size)
{
    void* memory = NULL;
    return posix_memalign(&memory, 64, size) ? NULL : memory;
}
#define report(...) fprintf(stderr, __VA_ARGS__)

#endif

enum JobKind { JOB_CALL, JOB_REMOVE, JOB_SAVE };

struct Job {
    struct Job* next;
    enum JobKind kind;
    // What the report calls it: a static string.
    const char* name;
    void (*work)(void*);
    void* context;
    char* path;
    void* data;
    size_t length;
    uint64_t queued;
    // A delayed call joins the queue at this time; 0 for every other job.
    uint64_t due;
    // A failed save goes back in the queue once.
    int retried;
    // A cache fill that wiiu_writer_drop_cache and a stop drop without running.
    int droppable;
};

struct Log {
    int used;
    int fd;
    // The writer thread is opening the file, with the lock let go.
    int opening;
    int closing;
    char* path;
    // Filled by the writers, swapped out and written by the writer thread.
    char* text;
    size_t length;
    size_t capacity;
    size_t dropped;
};

static const char* const jobNames[] = { "call", "remove", "save" };

static Lock queueLock;
// Woken when there's work or a flush is wanted, and, for flush waiters, after every pass.
static Condition workCondition;
static Condition passCondition;
static int initialized;
static int started;
static int inline_;
static int stopping;
static int running;
// Set once the app is ending: queued droppable jobs are skipped and new ones refused.
static volatile int cacheDropped;
// Set when a stop gave up on a thread that was still on a job. The thread starts no job after the
// one it is in, so nothing runs on it once the process starts to come apart.
static volatile int abandoned;
// Set under queueLock as the writer thread's loop ends, so a stop can wait for it with a bound.
static int threadDone;
static int flushWanted;
static uint64_t passesStarted;
static uint64_t passesDone;
// Held for a whole pass, so passes never overlap, the ones run on other threads included.
static Lock passLock;
// Set under queueLock while passLock's holder runs a pass. passLock is recursive on the Wii U, so a
// job that takes it again finds this set.
static int inPass;
static struct Job* head;
static struct Job* tail;
static unsigned queued;
// Calls asked for with a delay, oldest first, until their time comes. Under queueLock.
static struct Job* delayed;
static const char* volatile busyWith;
// Goes up as each job or log write starts and again as it ends, so it's odd while one runs.
static volatile uint32_t steps;
// Milliseconds of finished jobs and log writes, and the low 32 bits of nowMs() as the running one
// started.
static volatile uint32_t busyMs;
static volatile uint32_t busyFrom;

static Lock logLock;
static struct Log logs[LOGS_MAX];

// Since the last report.
static unsigned reportJobs;
static unsigned reportPeakQueue;
static uint64_t reportWorstDelay;
static uint64_t reportWorstJob;
static const char* reportWorstKind = "";
static size_t reportLogBytes;
static size_t reportDropped;
static uint64_t lastReport;
static uint64_t reportLongestPass;
static unsigned reportLongestPassJobs;
static unsigned reportSuperseded;
struct KindCount {
    const char* name;
    unsigned jobs;
    uint64_t worstDelay;
};
static struct KindCount reportKinds[KINDS_MAX];

// Failed saves and log writes since the start, and the errno of the last of each. Read by other
// threads without a lock: they're counters for a log line.
static volatile unsigned failedSaves;
static volatile unsigned failedLogWrites;
static volatile int lastSaveErrno;
static volatile int lastLogErrno;
// What the last note in the logs counted.
static unsigned notedSaves;
static unsigned notedLogWrites;

static void initialize(void)
{
    if (initialized)
        return;
    initialized = 1;
    lockInit(&queueLock);
    lockInit(&logLock);
    lockInit(&passLock);
    conditionInit(&workCondition);
    conditionInit(&passCondition);
}

// On the Wii U the constructor runs before main, and so before any thread can call in.
__attribute__((constructor)) static void initializeEarly(void)
{
    initialize();
}

static char* copyString(const char* text)
{
    size_t length = strlen(text) + 1;
    char* copy = malloc(length);
    if (copy)
        memcpy(copy, text, length);
    return copy;
}

static void (*stepHook)(void);

void wiiu_save_file_step_hook(void (*hook)(void))
{
    stepHook = hook;
}

// Every file call a save makes goes through this, so a test can stop the process after any of them.
static void step(void)
{
    if (stepHook)
        stepHook();
}

static int writeAll(int fd, const char* data, size_t length)
{
    while (length) {
        size_t chunk = length < SAVE_CHUNK ? length : SAVE_CHUNK;
        ssize_t wrote = write(fd, data, chunk);
        step();
        if (wrote <= 0)
            return -1;
        data += wrote;
        length -= wrote;
    }
    return 0;
}

static char* newPath(const char* path)
{
    size_t length = strlen(path);
    char* result = malloc(length + 5);
    if (result) {
        memcpy(result, path, length);
        memcpy(result + length, ".new", 5);
    }
    return result;
}

static int exists(const char* path)
{
    struct stat info;
    return !stat(path, &info);
}

#ifdef __WIIU__
// files.c's, when the app has it: a thread that defers its syncs still syncs here.
int wiiu_files_fsync_here(int fd) __attribute__((weak));
static int syncHere(int fd) { return wiiu_files_fsync_here ? wiiu_files_fsync_here(fd) : fsync(fd); }
#else
static int syncHere(int fd) { return fsync(fd); }
#endif

// Writes path.new whole, syncs and closes it, removes path and renames. Returns 0 when path has the
// new contents.
static int replaceFile(const char* path, const char* written, const void* data, size_t length)
{
    // A lone .new is the only whole copy, left by a save whose rename failed, so it becomes path
    // before .new gets opened again.
    if (!exists(path) && exists(written)) {
        int renamed = !rename(written, path);
        step();
        if (!renamed)
            return -1;
    }
    // A first save leaves an empty file under the real name, so that a lone .new always means the
    // old file went after the new one was complete.
    if (!exists(path)) {
        int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
        step();
        if (fd < 0)
            return -1;
        close(fd);
        step();
    }
    int fd = open(written, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    step();
    if (fd < 0)
        return -1;
    int ok = !writeAll(fd, data, length);
    ok = !syncHere(fd) && ok;
    step();
    ok = !close(fd) && ok;
    step();
    if (ok) {
        int removed = !unlink(path) || errno == ENOENT;
        step();
        if (removed) {
            int renamed = !rename(written, path);
            step();
            return renamed ? 0 : -1;
        }
    }
    int failure = errno;
    unlink(written);
    step();
    errno = failure;
    return -1;
}

int wiiu_save_file(const char* path, const void* data, size_t length)
{
    char* written = newPath(path);
    if (!written)
        return -1;
    int result = replaceFile(path, written, data, length);
    if (result)
        lastSaveErrno = errno;
    free(written);
    return result;
}

int wiiu_recover_file(const char* path)
{
    char* written = newPath(path);
    if (!written)
        return -1;
    int result = 0;
    if (exists(written)) {
        // With both there the save stopped before the old file went, so the old one is whole and the
        // new one may not be.
        if (exists(path))
            result = unlink(written) ? -1 : 1;
        else
            result = rename(written, path) ? -1 : 2;
    }
    free(written);
    return result;
}

// Returns 0, or -1 when a save failed.
static int runJob(struct Job* job)
{
    switch (job->kind) {
    case JOB_CALL:
        job->work(job->context);
        break;
    case JOB_REMOVE:
        unlink(job->path);
        break;
    case JOB_SAVE:
        if (wiiu_save_file(job->path, job->data, job->length)) {
            ++failedSaves;
            report("writer: can't save %s, errno %d%s\n", job->path, lastSaveErrno, job->retried ? "" : ", trying again");
            return -1;
        }
        break;
    }
    return 0;
}

// Jobs for a call or a remove whose own allocation failed, so it still goes through the queue in
// order. A remove's path has to fit in RESERVE_PATH. Slots are taken and given back under queueLock.
#define RESERVE_JOBS 4
#define RESERVE_PATH 256
static struct Job reserve[RESERVE_JOBS];
static char reservePaths[RESERVE_JOBS][RESERVE_PATH];
static int reserveTaken[RESERVE_JOBS];

static struct Job* takeReserve(const char* path)
{
    if (path && strlen(path) >= RESERVE_PATH)
        return NULL;
    initialize();
    struct Job* job = NULL;
    lock(&queueLock);
    for (int i = 0; i < RESERVE_JOBS && !job; ++i) {
        if (reserveTaken[i])
            continue;
        reserveTaken[i] = 1;
        job = &reserve[i];
        memset(job, 0, sizeof(*job));
        if (path)
            job->path = strcpy(reservePaths[i], path);
    }
    unlock(&queueLock);
    return job;
}

static void freeJob(struct Job* job)
{
    if (job >= reserve && job < reserve + RESERVE_JOBS) {
        lock(&queueLock);
        reserveTaken[job - reserve] = 0;
        unlock(&queueLock);
        return;
    }
    free(job->path);
    free(job->data);
    free(job);
}

// Writes out and syncs what each log has. Returns the bytes written.
static size_t flushLogs(void)
{
    size_t total = 0;
    for (int i = 0; i < LOGS_MAX; ++i) {
        lock(&logLock);
        struct Log* log = &logs[i];
        if (!log->used || (!log->length && !log->closing)) {
            unlock(&logLock);
            continue;
        }
        char* text = log->text;
        size_t length = log->length;
        int closing = log->closing;
        int fd = log->fd;
        if (fd < 0)
            log->opening = 1;
        log->text = NULL;
        log->length = 0;
        log->capacity = 0;
        reportDropped += log->dropped;
        log->dropped = 0;
        unlock(&logLock);

        if (fd < 0) {
            fd = open(log->path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
            lock(&logLock);
            log->fd = fd;
            log->opening = 0;
            unlock(&logLock);
        }
        if (fd >= 0 && length) {
            const char* at = text;
            size_t left = length;
            int retried = 0;
            while (left) {
                ssize_t wrote = write(fd, at, left);
                if (wrote <= 0) {
                    lastLogErrno = errno;
                    // One more try before the rest of this pass's lines are given up.
                    if (retried++)
                        break;
                    continue;
                }
                at += wrote;
                left -= wrote;
            }
            if (left || fsync(fd)) {
                if (!left)
                    lastLogErrno = errno;
                ++failedLogWrites;
            }
        } else if (fd < 0) {
            lastLogErrno = errno;
            if (length)
                ++failedLogWrites;
        }
        free(text);
        total += length;

        if (closing) {
            lock(&logLock);
            // A write since the swap waits for the next pass.
            int again = log->length != 0;
            if (!again) {
                if (fd >= 0)
                    close(fd);
                free(log->path);
                memset(log, 0, sizeof(*log));
            }
            unlock(&logLock);
        }
    }
    return total;
}

static int logsPending(void)
{
    int pending = 0;
    lock(&logLock);
    for (int i = 0; i < LOGS_MAX; ++i) {
        if (logs[i].used && (logs[i].length || logs[i].closing))
            pending = 1;
    }
    unlock(&logLock);
    return pending;
}

#ifdef __WIIU__
// files.c's, when the app has it.
uint32_t wiiu_files_bounced(void) __attribute__((weak));
static uint32_t bouncedSoFar(void) { return wiiu_files_bounced ? wiiu_files_bounced() : 0; }
// access.c's, when the app has it.
void wiiu_access_counts(uint32_t* asked, uint32_t* checked) __attribute__((weak));
static void accessCounts(uint32_t* asked, uint32_t* checked)
{
    *asked = *checked = 0;
    if (wiiu_access_counts)
        wiiu_access_counts(asked, checked);
}
#else
static uint32_t bouncedSoFar(void) { return 0; }
static void accessCounts(uint32_t* asked, uint32_t* checked) { wiiu_access_counts(asked, checked); }
#endif

static void noteInLogs(const char* text);

static void reportIfDue(uint64_t now, unsigned stillQueued)
{
    if (now - lastReport < WRITER_REPORT_MS)
        return;
    report("writer: queue %u, peak %u, %u jobs, worst delay %llu ms, worst job %llu ms %s, logs %u KiB, dropped %u KiB, "
        "aligned copies %u\n", stillQueued, reportPeakQueue, reportJobs, (unsigned long long)reportWorstDelay,
        (unsigned long long)reportWorstJob, reportWorstKind, (unsigned)(reportLogBytes / 1024), (unsigned)(reportDropped / 1024),
        (unsigned)bouncedSoFar());
    if (reportJobs) {
        char kinds[256];
        size_t used = 0;
        kinds[0] = 0;
        for (int i = 0; i < KINDS_MAX && reportKinds[i].name; ++i) {
            int wrote = snprintf(kinds + used, sizeof(kinds) - used, "%s%s %u (waited up to %llu ms)", used ? ", " : "",
                reportKinds[i].name, reportKinds[i].jobs, (unsigned long long)reportKinds[i].worstDelay);
            if (wrote < 0 || (size_t)wrote >= sizeof(kinds) - used)
                break;
            used += wrote;
        }
        report("writer: jobs %s, longest pass %llu ms with %u jobs, %u superseded saves dropped\n", kinds,
            (unsigned long long)reportLongestPass, reportLongestPassJobs, reportSuperseded);
    }
    if (failedSaves != notedSaves || failedLogWrites != notedLogWrites) {
        char note[160];
        snprintf(note, sizeof(note), "sd: %u saves and %u log writes failed so far, errno %d and %d\n", failedSaves,
            failedLogWrites, lastSaveErrno, lastLogErrno);
        report("writer: %s", note);
        noteInLogs(note);
        notedSaves = failedSaves;
        notedLogWrites = failedLogWrites;
    }
    static uint32_t lastAsked;
    uint32_t asked, checked;
    accessCounts(&asked, &checked);
    if (asked != lastAsked) {
        report("writer: file checks %u since the start, %u of them went to the card\n", (unsigned)asked, (unsigned)checked);
        lastAsked = asked;
    }
    memset(reportKinds, 0, sizeof(reportKinds));
    reportLongestPass = 0;
    reportLongestPassJobs = 0;
    reportSuperseded = 0;
    lastReport = now;
    reportJobs = 0;
    reportPeakQueue = stillQueued;
    reportWorstDelay = 0;
    reportWorstJob = 0;
    reportWorstKind = "";
    reportLogBytes = 0;
    reportDropped = 0;
}

static void countKind(const char* name, uint64_t delay)
{
    int i = 0;
    while (i < KINDS_MAX - 1 && reportKinds[i].name && strcmp(reportKinds[i].name, name))
        ++i;
    if (reportKinds[i].name && strcmp(reportKinds[i].name, name))
        name = "other";
    reportKinds[i].name = name;
    ++reportKinds[i].jobs;
    if (delay > reportKinds[i].worstDelay)
        reportKinds[i].worstDelay = delay;
}

static struct Job* takeSupersededSave(const struct Job* save);

static int touchesPath(const struct Job* jobs, const char* path)
{
    for (; jobs; jobs = jobs->next) {
        if ((jobs->kind == JOB_SAVE || jobs->kind == JOB_REMOVE) && !strcmp(jobs->path, path))
            return 1;
    }
    return 0;
}

// Puts a save that failed back for the next pass, unless a later save or remove of the same path is
// still to run, in rest (the rest of this pass) or in the queue. Returns 1 when the job is queued
// again, 0 when the caller still owns it.
static int requeueSave(struct Job* job, const struct Job* rest)
{
    job->retried = 1;
    job->next = NULL;
    lock(&queueLock);
    int taken = touchesPath(rest, job->path) || touchesPath(head, job->path);
    if (!taken) {
        job->queued = nowMs();
        if (tail)
            tail->next = job;
        else
            head = job;
        tail = job;
        ++queued;
    }
    unlock(&queueLock);
    return !taken;
}

// diag.c replaces this when the app links the shared log.
__attribute__((weak)) int wiiu_diag_writer_note(const char* text)
{
    (void)text;
    return -1;
}

// Appends a line to every open log's memory, to go out with the next pass.
static void noteInLogs(const char* text)
{
    int shared = wiiu_diag_writer_note(text);
    size_t length = strlen(text);
    lock(&logLock);
    for (int i = 0; i < LOGS_MAX; ++i) {
        struct Log* log = &logs[i];
        if (i == shared || !log->used || log->closing || log->length + length > LOG_LIMIT)
            continue;
        if (log->length + length > log->capacity) {
            size_t capacity = log->capacity ? log->capacity : 4096;
            while (capacity < log->length + length)
                capacity *= 2;
            char* grown = malloc(capacity);
            if (!grown)
                continue;
            if (log->length)
                memcpy(grown, log->text, log->length);
            free(log->text);
            log->text = grown;
            log->capacity = capacity;
        }
        memcpy(log->text + log->length, text, length);
        log->length += length;
    }
    unlock(&logLock);
}

// Puts jobs back at the front of the queue, ahead of anything that came in since. Returns how many.
static unsigned putBack(struct Job* jobs)
{
    unsigned count = 1;
    struct Job* last = jobs;
    while (last->next) {
        last = last->next;
        ++count;
    }
    lock(&queueLock);
    last->next = head;
    if (!head)
        tail = last;
    head = jobs;
    queued += count;
    unlock(&queueLock);
    return count;
}

// One pass: every job queued when it starts, in order, then the logs. A pass that's still short
// when it runs out takes what came in meanwhile, so a burst's last jobs don't wait for the next one.
// With a deadline (nowMs() time, 0 for none) no job starts past it, and the rest stay queued.
static int onWriter(void);

static void runPassUntil(uint64_t deadline)
{
    lock(&passLock);
    lock(&queueLock);
    inPass = 1;
    struct Job* job = head;
    head = tail = NULL;
    queued = 0;
    flushWanted = 0;
    ++passesStarted;
    unlock(&queueLock);

    uint64_t passStart = nowMs();
    unsigned passJobs = 0;
    while (job) {
        if (deadline && nowMs() >= deadline) {
            report("writer: out of time, %u jobs left queued\n", putBack(job));
            break;
        }
        if (abandoned && onWriter()) {
            report("writer: stop gave up, %u jobs left queued and not run\n", putBack(job));
            break;
        }
        if (job->droppable && cacheDropped) {
            struct Job* after = job->next;
            freeJob(job);
            job = after;
            continue;
        }
        struct Job* next = job->next;
        uint64_t start = nowMs();
        busyWith = job->name;
        busyFrom = (uint32_t)start;
        ++steps;
        int failed = runJob(job);
        uint64_t end = nowMs();
        busyMs += (uint32_t)(end - start);
        ++steps;
        busyWith = NULL;
        ++reportJobs;
        ++passJobs;
        if (start - job->queued > reportWorstDelay)
            reportWorstDelay = start - job->queued;
        countKind(job->name, start - job->queued);
        if (end - start > reportWorstJob) {
            reportWorstJob = end - start;
            reportWorstKind = job->name;
        }
        if (end - start >= WRITER_SLOW_JOB_MS)
            report("writer: slow job, %s took %llu ms after waiting %llu ms%s%s\n", job->name,
                (unsigned long long)(end - start), (unsigned long long)(start - job->queued), job->path ? " for " : "",
                job->path ? job->path : "");
        if (failed && !job->retried && requeueSave(job, next))
            ;
        else
            freeJob(job);
        job = next;
        if (!job && end - passStart < WRITER_PASS_TAKE_MORE_MS) {
            lock(&queueLock);
            job = head;
            head = tail = NULL;
            queued = 0;
            unlock(&queueLock);
        }
    }
    if (nowMs() - passStart > reportLongestPass) {
        reportLongestPass = nowMs() - passStart;
        reportLongestPassJobs = passJobs;
    }
    busyWith = "log";
    uint64_t logStart = nowMs();
    busyFrom = (uint32_t)logStart;
    ++steps;
    if (!(abandoned && onWriter()))
        reportLogBytes += flushLogs();
    busyMs += (uint32_t)(nowMs() - logStart);
    ++steps;
    busyWith = NULL;

    lock(&queueLock);
    ++passesDone;
    inPass = 0;
    unsigned left = queued;
    conditionWakeAll(&passCondition);
    unlock(&queueLock);
    reportIfDue(nowMs(), left);
    unlock(&passLock);
}

static void runPass(void)
{
    runPassUntil(0);
}

// The logs alone, for a write when there's no writer thread.
static void flushLogsHere(void)
{
    lock(&passLock);
    reportLogBytes += flushLogs();
    unlock(&passLock);
}

#ifdef __WIIU__

static OSThread writerThread;
static OSEvent wakeEvent;

static void wakeWriter(void)
{
    OSSignalEvent(&wakeEvent);
}

static void sleepUntilWoken(uint64_t ms)
{
    OSWaitEventWithTimeout(&wakeEvent, ms * 1000000ull);
}

static int onWriter(void)
{
    return OSGetCurrentThread() == &writerThread;
}

#else

static pthread_t writerThread;
static Lock wakeLock;
static Condition wakeCondition;
static int woken;

static void wakeWriter(void)
{
    lock(&wakeLock);
    woken = 1;
    pthread_cond_signal(&wakeCondition);
    unlock(&wakeLock);
}

static void sleepUntilWoken(uint64_t ms)
{
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_sec += ms / 1000;
    until.tv_nsec += (ms % 1000) * 1000000;
    if (until.tv_nsec >= 1000000000) {
        ++until.tv_sec;
        until.tv_nsec -= 1000000000;
    }
    lock(&wakeLock);
    if (!woken)
        pthread_cond_timedwait(&wakeCondition, &wakeLock, &until);
    woken = 0;
    unlock(&wakeLock);
}

static int onWriter(void)
{
    return pthread_equal(pthread_self(), writerThread);
}

#endif

// While video plays, decode has core 2 and passes come less often, counted from the end of the
// last one. Every file call a pass makes runs ContentRedirection's thread for core 2, which outranks
// every app thread. Otherwise they're counted from the last one's start, and a long queue brings the
// next one closer.
static int videoPlaying(void)
{
    static int held;
    int video = wiiu_threads_video_playing();
    if (video != held) {
        held = video;
        report("writer: %s, a pass at most every %u ms\n", video ? "video playing" : "no video",
            video ? WRITER_VIDEO_PASS_MS : WRITER_PASS_MS);
    }
    return video;
}

static uint64_t passInterval(int video, unsigned waiting)
{
    if (video)
        return WRITER_VIDEO_PASS_MS;
    return waiting >= WRITER_LONG_QUEUE ? WRITER_BUSY_PASS_MS : WRITER_PASS_MS;
}

// Delayed calls whose time has come join the end of the queue, or all of them when all is set.
// Answers when the next one is due, 0 when none are left. Call with queueLock held.
static uint64_t releaseDelayed(uint64_t now, int all)
{
    uint64_t next = 0;
    struct Job* kept = NULL;
    struct Job* keptTail = NULL;
    struct Job* job = delayed;
    while (job) {
        struct Job* after = job->next;
        job->next = NULL;
        if (all || job->due <= now) {
            job->queued = job->due;
            if (tail)
                tail->next = job;
            else
                head = job;
            tail = job;
            ++queued;
        } else {
            if (keptTail)
                keptTail->next = job;
            else
                kept = job;
            keptTail = job;
            if (!next || job->due < next)
                next = job->due;
        }
        job = after;
    }
    delayed = kept;
    return next;
}

static void releaseAllDelayed(void)
{
    lock(&queueLock);
    releaseDelayed(0, 1);
    unlock(&queueLock);
}

static int writerMain(void)
{
    uint64_t lastPass = nowMs() - WRITER_PASS_MS;
    for (;;) {
        uint64_t now = nowMs();
        lock(&queueLock);
        uint64_t nextDue = releaseDelayed(now, 0);
        int stop = stopping;
        int flush = flushWanted;
        int work = head != NULL;
        unsigned waiting = queued;
        unlock(&queueLock);
        int video = videoPlaying();
        uint64_t interval = passInterval(video, waiting);
        uint64_t nextPass = lastPass + interval;
        if (stop || flush || ((work || logsPending()) && now >= nextPass)) {
            uint64_t passStart = nowMs();
            runPass();
            lastPass = video ? nowMs() : passStart;
            if (stop) {
                lock(&queueLock);
                int more = head != NULL;
                unlock(&queueLock);
                if (abandoned || (!more && !logsPending()))
                    break;
            }
            continue;
        }
        uint64_t wait = now < nextPass ? nextPass - now : interval;
        if (nextDue && nextDue > now && nextDue - now < wait)
            wait = nextDue - now;
        if (lastReport + WRITER_REPORT_MS > now && lastReport + WRITER_REPORT_MS - now < wait)
            wait = lastReport + WRITER_REPORT_MS - now;
        sleepUntilWoken(wait);
        reportIfDue(nowMs(), queued);
    }
    lock(&queueLock);
    threadDone = 1;
    unlock(&queueLock);
    return 0;
}

#ifdef __WIIU__
static int writerEntry(int argc, const char** argv)
{
    (void)argc;
    (void)argv;
    return writerMain();
}
#else
static void* writerEntry(void* unused)
{
    (void)unused;
    writerMain();
    return NULL;
}
#endif

void wiiu_writer_start(void)
{
    initialize();
    lock(&queueLock);
    if (started) {
        unlock(&queueLock);
        return;
    }
    started = 1;
    const char* setting = getenv("WIIU_SD_WRITER");
    inline_ = setting && !strcmp(setting, "0");
    unlock(&queueLock);
    lastReport = nowMs();
    if (inline_) {
        report("writer: off, file work runs on the thread that asks for it\n");
        releaseAllDelayed();
        runPass();
        return;
    }
#ifdef __WIIU__
    OSInitEvent(&wakeEvent, FALSE, OS_EVENT_MODE_AUTO);
    static uint8_t stack[64 * 1024] __attribute__((aligned(16)));
    // Core 2 and priority 20 in threads.c's table: under the engine's 17, above the lowest where the
    // old sweep sat and waited to get a core back.
    int core = 2, priority = 20;
    wiiu_thread_place("SD_WRITER", &core, &priority);
    if (OSCreateThread(&writerThread, writerEntry, 0, NULL, stack + sizeof(stack), sizeof(stack), priority,
            (OSThreadAttributes)wiiu_thread_affinity(core))) {
        OSSetThreadName(&writerThread, "SD writer");
        OSResumeThread(&writerThread);
        running = 1;
    }
#else
    lockInit(&wakeLock);
    conditionInit(&wakeCondition);
    running = !pthread_create(&writerThread, NULL, writerEntry, NULL);
#endif
    if (!running) {
        report("writer: no thread, file work runs on the thread that asks for it\n");
        inline_ = 1;
        releaseAllDelayed();
        runPass();
        return;
    }
#ifdef __WIIU__
    report("writer: on core %d at priority %d, a pass at most every %u ms, %u ms while video plays\n", core, priority,
        WRITER_PASS_MS, WRITER_VIDEO_PASS_MS);
#else
    report("writer: a pass at most every %u ms, %u ms while video plays\n", WRITER_PASS_MS, WRITER_VIDEO_PASS_MS);
#endif
}

// A save still queued for the same path is dropped: the new one comes after it in the queue and
// writes the newer contents.
static struct Job* takeSupersededSave(const struct Job* save)
{
    struct Job* previous = NULL;
    for (struct Job* queuedJob = head; queuedJob; previous = queuedJob, queuedJob = queuedJob->next) {
        if (queuedJob->kind != JOB_SAVE || strcmp(queuedJob->path, save->path))
            continue;
        if (previous)
            previous->next = queuedJob->next;
        else
            head = queuedJob->next;
        if (tail == queuedJob)
            tail = previous;
        --queued;
        ++reportSuperseded;
        return queuedJob;
    }
    return NULL;
}

static void queueJob(struct Job* job)
{
    initialize();
    if (!job->name)
        job->name = jobNames[job->kind];
    job->queued = nowMs();
    struct Job* superseded = NULL;
    lock(&queueLock);
    // With the writer off a job runs here, after any a stop left queued when it ran out of time. While
    // a pass runs it waits in the queue for the next.
    int runNow = inline_ && !head;
    int passNow = inline_ && head && !inPass;
    int wasEmpty = !head;
    if (!runNow) {
        if (job->kind == JOB_SAVE)
            superseded = takeSupersededSave(job);
        if (tail)
            tail->next = job;
        else
            head = job;
        tail = job;
        if (++queued > reportPeakQueue)
            reportPeakQueue = queued;
    }
    int longNow = queued == WRITER_LONG_QUEUE;
    unlock(&queueLock);
    if (superseded)
        freeJob(superseded);
    if (runNow) {
        if (runJob(job)) {
            job->retried = 1;
            runJob(job);
        }
        freeJob(job);
    } else if (passNow)
        runPass();
    else if (running && (wasEmpty || longNow))
        wakeWriter();
}

// A save or remove that couldn't be queued for lack of memory: done here under passLock, once no
// pass runs, after taking out the older saves and removes of the path still queued, so the queue
// order and the one writer at a time both hold. Dropped and counted when passLock doesn't come free
// within WRITER_HERE_WAIT_MS, or when a job in a pass asked for it.
static void fileWorkHere(const char* path, const void* data, size_t length, int remove)
{
    initialize();
    uint64_t start = nowMs();
    int locked;
    while (!(locked = tryLock(&passLock)) && nowMs() - start < WRITER_HERE_WAIT_MS)
        sleepOneMs();
    if (locked && inPass) {
        unlock(&passLock);
        locked = 0;
    }
    if (!locked) {
        if (!remove) {
            ++failedSaves;
            lastSaveErrno = ENOMEM;
        }
        report("writer: no memory to queue a %s of %s, dropped\n", remove ? "remove" : "save", path);
        return;
    }
    struct Job* older = NULL;
    lock(&queueLock);
    struct Job** at = &head;
    tail = NULL;
    while (*at) {
        struct Job* job = *at;
        if ((job->kind == JOB_SAVE || job->kind == JOB_REMOVE) && !strcmp(job->path, path)) {
            *at = job->next;
            job->next = older;
            older = job;
            --queued;
        } else {
            tail = job;
            at = &job->next;
        }
    }
    unlock(&queueLock);
    while (older) {
        struct Job* after = older->next;
        freeJob(older);
        older = after;
    }
    if (remove)
        unlink(path);
    else if (wiiu_save_file(path, data, length)) {
        ++failedSaves;
        report("writer: can't save %s, errno %d\n", path, lastSaveErrno);
    }
    unlock(&passLock);
}

static int (*noWaitCheck)(void);

void wiiu_writer_no_wait_check(int (*check)(void))
{
    noWaitCheck = check;
}

// A spare job for a call with no memory for its own, waited for while the writer thread runs the
// jobs that hold them. NULL on the writer thread, whose call runs where it is with no pass beside it,
// on a thread noWaitCheck says never waits, and with no writer thread.
static struct Job* waitForReserve(const char* name)
{
    int (*check)(void) = noWaitCheck;
    if (check && check())
        return NULL;
    int reported = 0;
    for (;;) {
        lock(&queueLock);
        int wait = running && !onWriter();
        unlock(&queueLock);
        if (!wait)
            return NULL;
        if (!reported) {
            report("writer: no memory to queue %s, waiting for a spare job\n", name);
            reported = 1;
        }
        wiiu_writer_nudge();
        sleepOneMs();
        struct Job* job = takeReserve(NULL);
        if (job)
            return job;
    }
}

void wiiu_writer_call_as(const char* name, void (*work)(void*), void* context)
{
    struct Job* job = calloc(1, sizeof(*job));
    if (!job)
        job = takeReserve(NULL);
    if (!job)
        job = waitForReserve(name);
    if (!job) {
        report("writer: no memory to queue %s, running it here\n", name);
        work(context);
        return;
    }
    job->kind = JOB_CALL;
    job->name = name;
    job->work = work;
    job->context = context;
    queueJob(job);
}

int wiiu_writer_call_droppable(const char* name, void (*work)(void*), void* context)
{
    if (cacheDropped || abandoned)
        return 0;
    struct Job* job = calloc(1, sizeof(*job));
    if (!job)
        return 0;
    job->kind = JOB_CALL;
    job->name = name;
    job->work = work;
    job->context = context;
    job->droppable = 1;
    queueJob(job);
    return 1;
}

unsigned wiiu_writer_drop_cache(void)
{
    initialize();
    struct Job* dropped = NULL;
    struct Job* kept = NULL;
    struct Job* keptTail = NULL;
    unsigned count = 0, left = 0;
    lock(&queueLock);
    cacheDropped = 1;
    struct Job* job = head;
    head = tail = NULL;
    while (job) {
        struct Job* after = job->next;
        job->next = NULL;
        if (job->droppable) {
            job->next = dropped;
            dropped = job;
            ++count;
        } else {
            if (keptTail)
                keptTail->next = job;
            else
                kept = job;
            keptTail = job;
            ++left;
        }
        job = after;
    }
    head = kept;
    tail = keptTail;
    queued = left;
    unlock(&queueLock);
    while (dropped) {
        struct Job* after = dropped->next;
        freeJob(dropped);
        dropped = after;
    }
    if (count)
        report("writer: %u cache writes dropped, %u jobs kept\n", count, left);
    return count;
}

void wiiu_writer_call_after(const char* name, unsigned delayMs, void (*work)(void*), void* context)
{
    struct Job* job = calloc(1, sizeof(*job));
    if (!job)
        return;
    job->kind = JOB_CALL;
    job->name = name;
    job->work = work;
    job->context = context;
    initialize();
    lock(&queueLock);
    if (inline_) {
        // No writer thread to wait on, so it runs here and now.
        unlock(&queueLock);
        job->queued = nowMs();
        runJob(job);
        freeJob(job);
        return;
    }
    job->due = nowMs() + delayMs;
    job->queued = job->due;
    struct Job** at = &delayed;
    while (*at)
        at = &(*at)->next;
    *at = job;
    int wake = running;
    unlock(&queueLock);
    if (wake)
        wakeWriter();
}

void wiiu_writer_call(void (*work)(void*), void* context)
{
    wiiu_writer_call_as(jobNames[JOB_CALL], work, context);
}

void wiiu_writer_remove(const char* path)
{
    struct Job* job = calloc(1, sizeof(*job));
    char* copy = copyString(path);
    if (job && copy)
        job->path = copy;
    else {
        free(job);
        free(copy);
        job = takeReserve(path);
        if (!job) {
            fileWorkHere(path, NULL, 0, 1);
            return;
        }
    }
    job->kind = JOB_REMOVE;
    queueJob(job);
}

void wiiu_writer_save(const char* path, const void* data, size_t length)
{
    struct Job* job = calloc(1, sizeof(*job));
    char* copy = copyString(path);
    // Aligned, so each chunk goes to FSA in one call.
    void* bytes = alignedAlloc(length ? length : 1);
    if (!job || !copy || !bytes) {
        free(job);
        free(copy);
        free(bytes);
        fileWorkHere(path, data, length, 0);
        return;
    }
    memcpy(bytes, data, length);
    job->kind = JOB_SAVE;
    job->path = copy;
    job->data = bytes;
    job->length = length;
    queueJob(job);
}

void wiiu_writer_flush(void)
{
    initialize();
    lock(&queueLock);
    if (!running) {
        unlock(&queueLock);
        runPass();
        return;
    }
    // The next pass to start takes everything queued before now.
    uint64_t target = passesStarted + 1;
    flushWanted = 1;
    unlock(&queueLock);
    wakeWriter();
    lock(&queueLock);
    while (passesDone < target && running)
        conditionWait(&passCondition, &queueLock);
    unlock(&queueLock);
    // The thread ended first. Anything left runs here.
    if (passesDone < target)
        runPass();
}

void wiiu_writer_nudge(void)
{
    initialize();
    lock(&queueLock);
    int thread = running;
    if (thread)
        flushWanted = 1;
    unlock(&queueLock);
    if (thread)
        wakeWriter();
}

// A pass here that starts no job past deadline. 1 when it left nothing queued.
static int runPassHere(uint64_t deadline)
{
    runPassUntil(deadline);
    lock(&queueLock);
    int left = head != NULL;
    unlock(&queueLock);
    return !left;
}

int wiiu_writer_flush_for(unsigned ms)
{
    initialize();
    uint64_t deadline = nowMs() + ms;
    lock(&queueLock);
    if (!running) {
        unlock(&queueLock);
        return runPassHere(deadline);
    }
    uint64_t target = passesStarted + 1;
    flushWanted = 1;
    unlock(&queueLock);
    wakeWriter();
    // Polled, since Cafe's OSWaitCond has no timeout.
    for (;;) {
        lock(&queueLock);
        int done = passesDone >= target;
        int ended = !running;
        unlock(&queueLock);
        if (done)
            return 1;
        if (ended)
            return runPassHere(deadline);
        if (nowMs() >= deadline)
            return 0;
        sleepOneMs();
    }
}

int wiiu_writer_stop_for(unsigned ms)
{
    initialize();
    uint64_t start = nowMs();
    // What is only a cache is not worth the stop's time.
    wiiu_writer_drop_cache();
    lock(&queueLock);
    int wasRunning = running;
    stopping = 1;
    // Calls still waiting for their time are for a later run, so they don't hold the stop. They are
    // dropped without running, so a context can't be freed here.
    struct Job* notDue = delayed;
    delayed = NULL;
    unlock(&queueLock);
    while (notDue) {
        struct Job* after = notDue->next;
        freeJob(notDue);
        notDue = after;
    }
    if (wasRunning) {
        wakeWriter();
        for (;;) {
            lock(&queueLock);
            int done = threadDone;
            unlock(&queueLock);
            if (done)
                break;
            if (nowMs() - start >= ms) {
                // The thread may hold passLock, so nothing runs here. It ends after the job it is
                // in, and what is left stays queued.
                abandoned = 1;
                wakeWriter();
                const char* job = busyWith;
                report("writer: stop gave up after %u ms, busy with %s for %u ms\n", ms, job ? job : "nothing",
                    wiiu_writer_job_ms());
                return 0;
            }
            sleepOneMs();
        }
#ifdef __WIIU__
        int result;
        OSJoinThread(&writerThread, &result);
#else
        pthread_join(writerThread, NULL);
#endif
        lock(&queueLock);
        running = 0;
        conditionWakeAll(&passCondition);
        unlock(&queueLock);
    }
    // Anything that came in after the thread ended, as far as the bound allows. What's left runs
    // with the next job asked for, or the next flush.
    runPassUntil(start + ms);
    report("writer: stopped, last jobs took %llu ms\n", (unsigned long long)(nowMs() - start));
    lock(&queueLock);
    inline_ = 1;
    unlock(&queueLock);
    // A job queued after the pass above and before inline_ was set has no thread to take it.
    runPassUntil(start + ms);
    return 1;
}

void wiiu_writer_stop(void)
{
    wiiu_writer_stop_for(WRITER_STOP_MS);
}

void wiiu_writer_passes(uint64_t* begun, uint64_t* done)
{
    initialize();
    lock(&queueLock);
    if (begun)
        *begun = passesStarted;
    if (done)
        *done = passesDone;
    unlock(&queueLock);
}

uint32_t wiiu_writer_job_ms(void)
{
    return (steps & 1) ? (uint32_t)nowMs() - busyFrom : 0;
}

int wiiu_writer_stopping(void)
{
    lock(&queueLock);
    int answer = stopping || inline_;
    unlock(&queueLock);
    return answer;
}

const char* wiiu_writer_busy(void)
{
    return busyWith;
}

uint32_t wiiu_writer_steps(void)
{
    return steps;
}

uint32_t wiiu_writer_busy_ms(void)
{
    uint32_t running = steps & 1;
    uint32_t done = busyMs;
    return running ? done + ((uint32_t)nowMs() - busyFrom) : done;
}

// The previous run's log: name.txt keeps as name.prev.txt, anything else as path.prev.
static char* previousPath(const char* path)
{
    size_t length = strlen(path);
    char* result = malloc(length + 6);
    if (!result)
        return NULL;
    if (length > 4 && !strcmp(path + length - 4, ".txt")) {
        memcpy(result, path, length - 4);
        memcpy(result + length - 4, ".prev.txt", 10);
    } else {
        memcpy(result, path, length);
        memcpy(result + length, ".prev", 6);
    }
    return result;
}

// Moves a log with something in it aside, before the open that truncates it.
static void keepPreviousLog(const char* path)
{
    struct stat info;
    if (stat(path, &info) || info.st_size <= 0)
        return;
    char* kept = previousPath(path);
    if (!kept)
        return;
    unlink(kept);
    rename(path, kept);
    free(kept);
}

int wiiu_log_open(const char* path)
{
    initialize();
    char* copy = copyString(path);
    if (!copy)
        return -1;
    lock(&logLock);
    int index = -1;
    int alreadyOpen = 0;
    for (int i = 0; i < LOGS_MAX; ++i) {
        if (logs[i].used && !strcmp(logs[i].path, path))
            alreadyOpen = 1;
        if (!logs[i].used && index < 0)
            index = i;
    }
    // Held, so a second open of the same path can't move this run's log aside.
    if (!alreadyOpen && index >= 0)
        keepPreviousLog(path);
    if (index >= 0) {
        memset(&logs[index], 0, sizeof(logs[index]));
        logs[index].used = 1;
        logs[index].fd = -1;
        logs[index].path = copy;
    }
    unlock(&logLock);
    if (index < 0)
        free(copy);
    return index;
}

void wiiu_log_write(int index, const char* text, size_t length)
{
    if (index < 0 || index >= LOGS_MAX || !length)
        return;
    lock(&logLock);
    struct Log* log = &logs[index];
    int wasEmpty = !log->length;
    if (log->used && !log->closing) {
        if (log->length + length > LOG_LIMIT)
            log->dropped += length;
        else {
            if (log->length + length > log->capacity) {
                size_t capacity = log->capacity ? log->capacity : 4096;
                while (capacity < log->length + length)
                    capacity *= 2;
                // Aligned, so the writer hands it to FSA as it is.
                char* grown = alignedAlloc(capacity);
                if (grown && log->length)
                    memcpy(grown, log->text, log->length);
                if (grown) {
                    free(log->text);
                    log->text = grown;
                    log->capacity = capacity;
                }
            }
            if (log->length + length <= log->capacity) {
                memcpy(log->text + log->length, text, length);
                log->length += length;
            } else
                log->dropped += length;
        }
    }
    unlock(&logLock);
    lock(&queueLock);
    int runNow = inline_;
    unlock(&queueLock);
    if (runNow)
        flushLogsHere();
    else if (running && wasEmpty)
        wakeWriter();
}

unsigned wiiu_sd_failures(unsigned* saves, unsigned* logWrites, int* saveErrno, int* logErrno)
{
    if (saves)
        *saves = failedSaves;
    if (logWrites)
        *logWrites = failedLogWrites;
    if (saveErrno)
        *saveErrno = lastSaveErrno;
    if (logErrno)
        *logErrno = lastLogErrno;
    return failedSaves + failedLogWrites;
}

int wiiu_sd_health(const char* directory, char* line, size_t size)
{
    static const char probe[] = "wiiu sd health probe\n";
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s/health.tmp", directory);
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    int failure = 0;
    if (fd < 0)
        failure = errno;
    else {
        // A short write sets no errno, so a stale one mustn't stand in for it.
        errno = 0;
        if (write(fd, probe, sizeof(probe) - 1) != (ssize_t)sizeof(probe) - 1 || fsync(fd))
            failure = errno ? errno : EIO;
        if (close(fd) && !failure)
            failure = errno;
    }
    if (!failure) {
        char back[sizeof(probe)];
        memset(back, 0, sizeof(back));
        fd = open(path, O_RDONLY);
        errno = 0;
        ssize_t got = fd < 0 ? -1 : read(fd, back, sizeof(probe) - 1);
        if (fd >= 0)
            close(fd);
        if (got != (ssize_t)sizeof(probe) - 1 || memcmp(back, probe, sizeof(probe) - 1))
            failure = errno ? errno : EIO;
    }
    unlink(path);
    if (failure) {
        snprintf(line, size, "sd: can't write %s, errno %d (%s)", directory, failure, strerror(failure));
        return -1;
    }
    snprintf(line, size, "sd: writable");
    return 0;
}

int wiiu_sd_space(const char* directory, char* line, size_t size)
{
    struct statvfs space;
    if (statvfs(directory, &space)) {
        snprintf(line, size, "sd: free space unknown, errno %d", errno);
        return -1;
    }
    snprintf(line, size, "sd: %llu MiB free", (unsigned long long)space.f_bavail * space.f_frsize / (1024 * 1024));
    return 0;
}

void wiiu_log_close(int index)
{
    if (index < 0 || index >= LOGS_MAX)
        return;
    lock(&logLock);
    if (logs[index].used)
        logs[index].closing = 1;
    unlock(&logLock);
    lock(&queueLock);
    int runNow = inline_;
    unlock(&queueLock);
    if (runNow)
        flushLogsHere();
    else if (running)
        wakeWriter();
}

void wiiu_log_write_now(int index, const char* text, size_t length)
{
    if (index < 0 || index >= LOGS_MAX)
        return;
    struct Log* log = &logs[index];
    if (!log->used)
        return;
    // The writer may be swapping the lines out or opening the file, so the lines held and an open
    // here only happen with the lock free, and the text alone goes out to a file already open.
    int locked = tryLock(&logLock);
    if (locked && log->fd < 0 && !log->opening)
        log->fd = open(log->path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    int fd = log->fd;
    if (fd >= 0) {
        if (locked && log->length) {
            if (write(fd, log->text, log->length) > 0)
                log->length = 0;
        }
        if (length)
            write(fd, text, length);
        fsync(fd);
    }
    if (locked)
        unlock(&logLock);
}
