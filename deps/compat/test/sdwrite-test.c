/*
 * sdwrite.c on the Mac. Stops a save after each file call it makes, in a child process that exits
 * right there the way a power cut would, then checks that recovery leaves either the old contents
 * or the new, whole. Then runs the writer thread's jobs, logs, flush and stop.
 */

#include "wiiucompat.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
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

static char directory[256];

static void pathFor(char* out, size_t size, const char* name)
{
    snprintf(out, size, "%s/%s", directory, name);
}

// The file's contents, or NULL when it isn't there. *length gets its size.
static char* readFile(const char* path, size_t* length)
{
    FILE* file = fopen(path, "rb");
    if (!file)
        return NULL;
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    fseek(file, 0, SEEK_SET);
    char* data = malloc(size + 1);
    *length = fread(data, 1, size, file);
    data[*length] = 0;
    fclose(file);
    return data;
}

static void writeFile(const char* path, const char* data, size_t length)
{
    FILE* file = fopen(path, "wb");
    fwrite(data, 1, length, file);
    fclose(file);
}

static int exists(const char* path)
{
    struct stat info;
    return !stat(path, &info);
}

static int stepsLeft;

static void stopHere(void)
{
    if (!stepsLeft--)
        _exit(3);
}

// Runs a save in a child that stops after steps file calls. Returns 1 when the save finished first.
static int saveStoppingAfter(const char* path, const char* data, size_t length, int steps)
{
    pid_t child = fork();
    if (!child) {
        stepsLeft = steps;
        wiiu_save_file_step_hook(stopHere);
        _exit(wiiu_save_file(path, data, length) ? 1 : 0);
    }
    int status = 0;
    waitpid(child, &status, 0);
    CHECK(WIFEXITED(status), "child didn't exit");
    int code = WEXITSTATUS(status);
    CHECK(code == 0 || code == 3, "save failed with %d at step %d", code, steps);
    return code == 0;
}

static char* pattern(size_t length, char seed)
{
    char* data = malloc(length);
    for (size_t i = 0; i < length; ++i)
        data[i] = (char)(seed + i % 23);
    return data;
}

// Every stop point, with an old file there or not. After recovery the file holds the old contents
// or the new ones, never a mix, and once the old file was removed it's always the new.
static void testInterruptedSaves(int withOld)
{
    char path[512], written[512];
    pathFor(path, sizeof(path), withOld ? "index.dat" : "first.dat");
    snprintf(written, sizeof(written), "%s.new", path);
    // Three chunks' worth, so the stops fall between writes too.
    size_t newLength = 150 * 1024 + 17;
    char* newData = pattern(newLength, 'a');
    const char* oldData = "old contents\n";
    int finished = 0;
    int sawNew = 0;
    int points = 0;
    for (int steps = 0; !finished && steps < 100; ++steps) {
        unlink(path);
        unlink(written);
        if (withOld)
            writeFile(path, oldData, strlen(oldData));
        finished = saveStoppingAfter(path, newData, newLength, steps);
        ++points;
        int recovered = wiiu_recover_file(path);
        CHECK(recovered >= 0, "recovery failed after %d steps", steps);
        CHECK(!exists(written), "%s left after recovery at %d steps", written, steps);
        size_t length = 0;
        char* contents = readFile(path, &length);
        int isNew = contents && length == newLength && !memcmp(contents, newData, newLength);
        int isOld = withOld ? contents && length == strlen(oldData) && !memcmp(contents, oldData, length)
                            : !contents || !length;
        CHECK(isNew || isOld, "after %d steps the file is neither old nor new (%zu bytes)", steps, length);
        CHECK(!sawNew || isNew, "after %d steps the file went back to the old contents", steps);
        sawNew = sawNew || isNew;
        if (finished)
            CHECK(isNew && recovered == 0, "a finished save left %d to recover", recovered);
        free(contents);
    }
    CHECK(finished, "the save never finished");
    printf("interrupted saves %s an old file: %d stop points, each recovered\n", withOld ? "over" : "without", points);
    free(newData);
}

static const char* blockPath;

// Puts a folder with a file in it where blockPath was, once a save has removed it, so the rename
// onto it fails.
static void blockRename(void)
{
    char inside[600];
    if (!blockPath || exists(blockPath))
        return;
    mkdir(blockPath, 0777);
    snprintf(inside, sizeof(inside), "%s/x", blockPath);
    writeFile(inside, "x", 1);
    blockPath = NULL;
}

// A save whose rename fails leaves its .new as the only whole copy. A save after it, stopped at any
// point, never leaves less than that copy.
static void testRetryAfterFailedRename(void)
{
    char path[512], written[512], inside[600];
    pathFor(path, sizeof(path), "retry.dat");
    snprintf(written, sizeof(written), "%s.new", path);
    snprintf(inside, sizeof(inside), "%s/x", path);
    const char* firstData = "first whole save\n";
    size_t firstLength = strlen(firstData);
    writeFile(path, "old contents\n", 13);
    blockPath = path;
    wiiu_save_file_step_hook(blockRename);
    CHECK(wiiu_save_file(path, firstData, firstLength) == -1, "a save onto a folder worked");
    wiiu_save_file_step_hook(NULL);
    unlink(inside);
    rmdir(path);
    size_t length = 0;
    char* contents = readFile(written, &length);
    CHECK(!exists(path) && contents && length == firstLength && !memcmp(contents, firstData, length), "the failed rename didn't keep a whole .new");
    free(contents);

    size_t newLength = 150 * 1024 + 17;
    char* newData = pattern(newLength, 'k');
    int finished = 0;
    int points = 0;
    for (int steps = 0; !finished && steps < 100; ++steps) {
        unlink(path);
        writeFile(written, firstData, firstLength);
        finished = saveStoppingAfter(path, newData, newLength, steps);
        ++points;
        CHECK(wiiu_recover_file(path) >= 0, "recovery failed after %d steps", steps);
        contents = readFile(path, &length);
        int isNew = contents && length == newLength && !memcmp(contents, newData, newLength);
        int isFirst = contents && length == firstLength && !memcmp(contents, firstData, length);
        CHECK(isNew || isFirst, "after %d steps the file is neither the first save nor the new one (%zu bytes)", steps, length);
        free(contents);
    }
    CHECK(finished, "the save after a failed rename never finished");
    printf("a save after a failed rename: %d stop points, the whole copy kept at each\n", points);
    free(newData);
}

static void testLeftovers(void)
{
    char path[512], written[512];
    pathFor(path, sizeof(path), "leftover.dat");
    snprintf(written, sizeof(written), "%s.new", path);
    writeFile(path, "whole", 5);
    writeFile(written, "hal", 3);
    CHECK(wiiu_recover_file(path) == 1, "a .new beside its file wasn't dropped");
    size_t length = 0;
    char* contents = readFile(path, &length);
    CHECK(contents && length == 5 && !memcmp(contents, "whole", 5), "the whole file changed");
    free(contents);
    unlink(path);
    writeFile(written, "done", 4);
    CHECK(wiiu_recover_file(path) == 2, "a lone .new wasn't renamed");
    contents = readFile(path, &length);
    CHECK(contents && length == 4 && !memcmp(contents, "done", 4), "the lone .new didn't become the file");
    free(contents);
    CHECK(wiiu_recover_file(path) == 0, "a file with no .new had something to recover");
}

static char order[64];
static int orderLength;

static void remember(void* context)
{
    order[orderLength++] = *(const char*)context;
}

static void sleep50(void* unused)
{
    (void)unused;
    usleep(50000);
}

static void sleep1050(void* unused)
{
    (void)unused;
    usleep(1050000);
}

static int saveSteps;

static void countStep(void)
{
    ++saveSteps;
}

static uint64_t millisecondsNow(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static volatile int jobsDone;

static void countJob(void* unused)
{
    (void)unused;
    ++jobsDone;
}

static void testWriter(void)
{
    char saved[512], removed[512], logPath[512];
    pathFor(saved, sizeof(saved), "saved.dat");
    pathFor(removed, sizeof(removed), "removed.dat");
    pathFor(logPath, sizeof(logPath), "log.txt");
    writeFile(removed, "x", 1);

    // Queued before the start, the way an app's first log lines are.
    int log = wiiu_log_open(logPath);
    CHECK(log >= 0, "no log");
    wiiu_log_write(log, "one\n", 4);
    static const char a = 'a', b = 'b', c = 'c';
    wiiu_writer_call(remember, (void*)&a);
    // Two saves of one path while both are queued: only the later one runs, and it runs after the
    // jobs between them, in its own place in the queue. saved below gets two as well.
    char superseded[512], fresh[512];
    pathFor(superseded, sizeof(superseded), "superseded.dat");
    pathFor(fresh, sizeof(fresh), "fresh.dat");
    wiiu_save_file_step_hook(countStep);
    wiiu_save_file(superseded, "zero", 4);
    saveSteps = 0;
    wiiu_save_file(superseded, "none", 4);
    int oneSave = saveSteps;
    saveSteps = 0;
    wiiu_save_file(fresh, "none", 4);
    int oneFirstSave = saveSteps;
    saveSteps = 0;
    wiiu_writer_save(superseded, "older", 5);
    wiiu_writer_call_as("named", remember, (void*)&b);
    wiiu_writer_save(superseded, "newer", 5);
    wiiu_writer_start();
    wiiu_writer_save(saved, "first", 5);
    wiiu_writer_call(remember, (void*)&b);
    wiiu_writer_remove(removed);
    wiiu_writer_save(saved, "second", 6);
    wiiu_writer_call(remember, (void*)&c);
    wiiu_log_write(log, "two\n", 4);
    wiiu_writer_flush();
    size_t length = 0;
    char* contents = NULL;
    // superseded's pair is one save. saved's is one too unless the writer's first pass took its first save
    // before the second came in, since the writer is running by then.
    CHECK(saveSteps == oneSave + oneFirstSave || saveSteps == 2 * oneSave + oneFirstSave,
        "two pairs of queued saves took %d file calls, one of each takes %d", saveSteps, oneSave + oneFirstSave);
    wiiu_save_file_step_hook(NULL);
    contents = readFile(superseded, &length);
    CHECK(contents && length == 5 && !memcmp(contents, "newer", 5), "the superseding save didn't land");
    free(contents);

    // A 50 ms job counts about 50 ms of the writer's busy time.
    uint32_t busy = wiiu_writer_busy_ms();
    wiiu_writer_call(sleep50, NULL);
    wiiu_writer_flush();
    uint32_t took = wiiu_writer_busy_ms() - busy;
    CHECK(took >= 45 && took < 1000, "a 50 ms job counted %u ms busy", took);

    // A job over a second gets its own line, the quick ones don't.
    char slowLog[512];
    pathFor(slowLog, sizeof(slowLog), "slow.txt");
    fflush(stderr);
    int savedStderr = dup(2);
    int slowFd = open(slowLog, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    dup2(slowFd, 2);
    close(slowFd);
    wiiu_writer_call(sleep50, NULL);
    wiiu_writer_call_as("slow", sleep1050, NULL);
    wiiu_writer_flush();
    fflush(stderr);
    dup2(savedStderr, 2);
    close(savedStderr);
    contents = readFile(slowLog, &length);
    CHECK(contents && strstr(contents, "writer: slow job, slow took ") && strstr(contents, " ms after waiting "),
        "no slow job line: %s", contents ? contents : "nothing");
    CHECK(contents && !strstr(contents, "slow job, call"), "a 50 ms job got a slow job line");
    free(contents);

    CHECK(orderLength == 4 && !memcmp(order, "abbc", 4), "jobs ran out of order: %.*s", orderLength, order);
    CHECK(!exists(removed), "the remove didn't happen");
    contents = readFile(saved, &length);
    CHECK(contents && length == 6 && !memcmp(contents, "second", 6), "the later save didn't win");
    free(contents);
    contents = readFile(logPath, &length);
    CHECK(contents && !strcmp(contents, "one\ntwo\n"), "log has %s", contents ? contents : "nothing");
    free(contents);

    // Lines written after a flush wait for the next pass, which a flush brings forward.
    wiiu_log_write(log, "three\n", 6);
    contents = readFile(logPath, &length);
    CHECK(contents && !strcmp(contents, "one\ntwo\n"), "a line went out before its pass");
    free(contents);
    wiiu_writer_flush();
    contents = readFile(logPath, &length);
    CHECK(contents && !strcmp(contents, "one\ntwo\nthree\n"), "log has %s", contents ? contents : "nothing");
    free(contents);

    // A long queue brings the next pass closer than the usual 3 s: 40 jobs right after a pass all
    // run well inside it, with no flush.
    wiiu_writer_flush();
    jobsDone = 0;
    uint64_t queuedAt = millisecondsNow();
    for (int i = 0; i < 40; ++i)
        wiiu_writer_call(countJob, NULL);
    while (jobsDone < 40 && millisecondsNow() - queuedAt < 5000)
        usleep(10000);
    uint64_t tookMs = millisecondsNow() - queuedAt;
    CHECK(jobsDone == 40 && tookMs < 2500, "40 queued jobs took %llu ms to run", (unsigned long long)tookMs);
    printf("writer: 40 queued jobs ran %llu ms after they came in, a long queue doesn't wait the 3 s\n",
        (unsigned long long)tookMs);

    wiiu_log_write(log, "four\n", 5);
    wiiu_log_close(log);
    wiiu_writer_call(remember, (void*)&a);
    wiiu_writer_stop();
    CHECK(orderLength == 5, "stop didn't run what was queued");
    contents = readFile(logPath, &length);
    CHECK(contents && !strcmp(contents, "one\ntwo\nthree\nfour\n"), "log has %s", contents ? contents : "nothing");
    free(contents);

    // After the stop, jobs run on the thread that asks.
    wiiu_writer_call(remember, (void*)&b);
    CHECK(orderLength == 6, "a job after the stop didn't run at once");
    printf("writer: jobs in order, a superseded save dropped, logs, flush and stop\n");
}

// WIIU_SD_WRITER=0: every job and log line goes out on the caller's thread.
static void testOff(void)
{
    pid_t child = fork();
    if (!child) {
        setenv("WIIU_SD_WRITER", "0", 1);
        char logPath[512];
        pathFor(logPath, sizeof(logPath), "off.txt");
        wiiu_writer_start();
        int log = wiiu_log_open(logPath);
        wiiu_log_write(log, "now\n", 4);
        size_t length = 0;
        char* contents = readFile(logPath, &length);
        int ok = contents && !strcmp(contents, "now\n");
        static const char d = 'd';
        wiiu_writer_call(remember, (void*)&d);
        ok = ok && orderLength == 1;
        // A delayed call has no thread to wait on, so it runs at once.
        jobsDone = 0;
        wiiu_writer_call_after("late", 60000, countJob, NULL);
        ok = ok && jobsDone == 1;
        _exit(ok ? 0 : 1);
    }
    int status = 0;
    waitpid(child, &status, 0);
    CHECK(WIFEXITED(status) && !WEXITSTATUS(status), "WIIU_SD_WRITER=0 didn't run things at once");
    printf("writer off: jobs and log lines run at once\n");
}

// The crash path: what the log held and the crash line land at once, in order.
static void testWriteNow(void)
{
    char logPath[512];
    pathFor(logPath, sizeof(logPath), "crash.txt");
    int log = wiiu_log_open(logPath);
    wiiu_log_write(log, "held\n", 5);
    wiiu_log_write_now(log, "crash\n", 6);
    size_t length = 0;
    char* contents = readFile(logPath, &length);
    CHECK(contents && !strcmp(contents, "held\ncrash\n"), "crash log has %s", contents ? contents : "nothing");
    free(contents);
    char fill[1024 - 11];
    memset(fill, 'x', sizeof(fill));
    wiiu_log_write(log, fill, sizeof(fill));
    wiiu_log_write_now(log, NULL, 0);
    contents = readFile(logPath, &length);
    CHECK(contents && length == 1024, "the file isn't at the byte cap: %zu", length);
    free(contents);
    wiiu_log_write_now(log, "crash after cap\n", 16);
    contents = readFile(logPath, &length);
    CHECK(contents && length == 1040 && !memcmp(contents + 1024, "crash after cap\n", 16), "direct crash didn't append past the cap");
    free(contents);
    printf("crash path: held lines and the crash line written at once\n");
}

// The last run's log is kept as name.prev.txt, and an empty one isn't.
static void testPreviousLog(void)
{
    char logPath[512], prevPath[512];
    pathFor(logPath, sizeof(logPath), "log.txt");
    pathFor(prevPath, sizeof(prevPath), "log.prev.txt");
    writeFile(logPath, "run one\n", 8);
    int log = wiiu_log_open(logPath);
    CHECK(!exists(logPath), "log.txt still there after the open");
    size_t length = 0;
    char* contents = readFile(prevPath, &length);
    CHECK(contents && !strcmp(contents, "run one\n"), "log.prev.txt has %s", contents ? contents : "nothing");
    free(contents);
    // The same path opened again in this run doesn't move this run's log.
    wiiu_log_write(log, "run two\n", 8);
    wiiu_writer_flush();
    int again = wiiu_log_open(logPath);
    contents = readFile(prevPath, &length);
    CHECK(contents && !strcmp(contents, "run one\n"), "second open moved the log: %s", contents ? contents : "nothing");
    free(contents);
    wiiu_log_close(again);
    wiiu_log_close(log);
    wiiu_writer_flush();
    // An empty log isn't worth keeping over a real one.
    writeFile(logPath, "", 0);
    log = wiiu_log_open(logPath);
    contents = readFile(prevPath, &length);
    CHECK(contents && !strcmp(contents, "run one\n"), "empty log replaced the kept one: %s", contents ? contents : "nothing");
    free(contents);
    wiiu_log_close(log);
    wiiu_writer_flush();
    // A name that doesn't end in .txt gets .prev on the end.
    char oddPath[512], oddPrev[512];
    pathFor(oddPath, sizeof(oddPath), "trace");
    pathFor(oddPrev, sizeof(oddPrev), "trace.prev");
    writeFile(oddPath, "x", 1);
    log = wiiu_log_open(oddPath);
    CHECK(exists(oddPrev), "trace.prev wasn't made");
    wiiu_log_close(log);
    wiiu_writer_flush();
    printf("previous log: kept as log.prev.txt, once per run\n");
}

// The health line, a failed save counted with its errno and tried twice, and the note in the log.
static void testHealthAndFailures(void)
{
    char line[200];
    CHECK(!wiiu_sd_health(directory, line, sizeof(line)), "health failed: %s", line);
    CHECK(!strcmp(line, "sd: writable"), "health line is %s", line);
    CHECK(!wiiu_sd_space(directory, line, sizeof(line)) && !strncmp(line, "sd: ", 4) && strstr(line, " MiB free"), "space line is %s", line);
    char missing[512];
    pathFor(missing, sizeof(missing), "no-such-folder");
    CHECK(wiiu_sd_health(missing, line, sizeof(line)) == -1, "health passed for a missing folder");
    CHECK(strstr(line, "can't write") && strstr(line, "errno 2"), "health failure line is %s", line);
    char probe[512];
    pathFor(probe, sizeof(probe), "health.tmp");
    CHECK(!exists(probe), "health.tmp left behind");

    unsigned before = wiiu_sd_failures(NULL, NULL, NULL, NULL);
    char bad[512];
    pathFor(bad, sizeof(bad), "no-such-folder/save.txt");
    wiiu_writer_save(bad, "x", 1);
    wiiu_writer_flush();
    wiiu_writer_flush();
    unsigned saves = 0;
    int saveErrno = 0;
    unsigned total = wiiu_sd_failures(&saves, NULL, &saveErrno, NULL);
    CHECK(total - before == 2, "a failed save counted %u times, wanted the try and the retry", total - before);
    CHECK(saveErrno == 2, "save errno %d", saveErrno);
    printf("sd health: line for a good and a missing folder, failed save retried once and counted\n");
}

static volatile uint64_t lateRanAt;

static void noteLate(void* unused)
{
    (void)unused;
    lateRanAt = millisecondsNow();
}

// A call with a delay stays off the queue until its time, the writer does other jobs meanwhile and
// is not held by it, and a stop drops one that isn't due.
static void testCallAfter(void)
{
    pid_t child = fork();
    if (!child) {
        int ok = 1;
        // Asked for before the start, the way the log's free space job is.
        uint64_t asked = millisecondsNow();
        wiiu_writer_call_after("late", 700, noteLate, NULL);
        wiiu_writer_start();
        static const char a = 'a';
        wiiu_writer_call(remember, (void*)&a);
        wiiu_writer_flush();
        ok = ok && orderLength == 1 && !lateRanAt;
        usleep(300000);
        ok = ok && !lateRanAt;
        // The writer isn't held while the call waits.
        jobsDone = 0;
        wiiu_writer_call(countJob, NULL);
        wiiu_writer_flush();
        ok = ok && jobsDone == 1 && !lateRanAt;
        while (!lateRanAt && millisecondsNow() - asked < 6000)
            usleep(10000);
        ok = ok && lateRanAt && lateRanAt - asked >= 700;
        // Not due at the stop: dropped, and the stop is quick.
        lateRanAt = 0;
        wiiu_writer_call_after("never", 60000, noteLate, NULL);
        uint64_t stopAt = millisecondsNow();
        wiiu_writer_stop();
        ok = ok && !lateRanAt && millisecondsNow() - stopAt < 1500;
        _exit(ok ? 0 : 1);
    }
    int status = 0;
    waitpid(child, &status, 0);
    CHECK(WIFEXITED(status) && !WEXITSTATUS(status), "a delayed call ran early, held the writer or survived the stop");
    printf("writer: a delayed call waits for its time, doesn't hold the queue, and a stop drops it\n");
}

int main(void)
{
    snprintf(directory, sizeof(directory), "%s/sdwrite-test-XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    if (!mkdtemp(directory)) {
        perror("mkdtemp");
        return 1;
    }
    testInterruptedSaves(1);
    testInterruptedSaves(0);
    testLeftovers();
    testRetryAfterFailedRename();
    testOff();
    testCallAfter();
    testWriteNow();
    testWriter();
    testPreviousLog();
    testHealthAndFailures();
    char command[600];
    snprintf(command, sizeof(command), "rm -rf '%s'", directory);
    if (system(command))
        fprintf(stderr, "couldn't remove %s\n", directory);
    if (failures) {
        fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    printf("sdwrite-test passed\n");
    return 0;
}
