/*
 * posixcalls.c on the Mac: pread and pwrite leave the file position alone, a timed lock waits out
 * its deadline or takes the mutex when it frees, sysconf's answers, fcntl's descriptor flags,
 * clock_nanosleep's clocks, flags and remainder.
 */

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

ssize_t wiiu_pread(int fd, void* buffer, size_t length, off_t offset);
ssize_t wiiu_pwrite(int fd, const void* data, size_t length, off_t offset);
int wiiu_pthread_mutex_timedlock(pthread_mutex_t* mutex, const struct timespec* deadline);
long wiiu_sysconf(int name);
int wiiu_clock_nanosleep(clockid_t clock, int flags, const struct timespec* request, struct timespec* remain);
int wiiu_fcntl_fd(int fd, int command, int value);
int wiiu_sleep_ticks(const struct timespec* request, uint32_t tickRate, int64_t* ticks);
int wiiu_nanosleep(const struct timespec* request, struct timespec* remain, uint32_t tickRate, void (*sleepTicks)(int64_t));

#ifndef TIMER_ABSTIME
#define TIMER_ABSTIME 1
#endif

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

// posixcalls.c's seeks come here; the one numbered failSeekAt fails with EIO.
static int seeks, failSeekAt;

off_t failseek_lseek(int fd, off_t offset, int whence)
{
    if (++seeks == failSeekAt) {
        errno = EIO;
        return -1;
    }
    return lseek(fd, offset, whence);
}

static double seconds(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec + now.tv_nsec / 1e9;
}

static struct timespec after(clockid_t clock, long ms)
{
    struct timespec t;
    clock_gettime(clock, &t);
    t.tv_nsec += ms * 1000000L;
    t.tv_sec += t.tv_nsec / 1000000000L;
    t.tv_nsec %= 1000000000L;
    return t;
}

static void files(void)
{
    char path[] = "/tmp/posixcalls-test-XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0, "mkstemp");
    CHECK(write(fd, "0123456789", 10) == 10, "write");
    CHECK(lseek(fd, 3, SEEK_SET) == 3, "seek");

    char buffer[8] = { 0 };
    CHECK(wiiu_pread(fd, buffer, 4, 6) == 4 && !memcmp(buffer, "6789", 4), "pread at 6: %s", buffer);
    CHECK(lseek(fd, 0, SEEK_CUR) == 3, "pread moved the position");
    CHECK(wiiu_pread(fd, buffer, 4, 8) == 2, "pread across the end");
    CHECK(wiiu_pread(fd, buffer, 4, 40) == 0, "pread past the end");
    CHECK(wiiu_pwrite(fd, "ab", 2, 1) == 2, "pwrite");
    CHECK(lseek(fd, 0, SEEK_CUR) == 3, "pwrite moved the position");
    CHECK(wiiu_pread(fd, buffer, 4, 0) == 4 && !memcmp(buffer, "0ab3", 4), "after pwrite: %.4s", buffer);
    CHECK(wiiu_pwrite(fd, "z", 1, 12) == 1, "pwrite past the end");
    CHECK(lseek(fd, 0, SEEK_END) == 13, "length after a pwrite past the end");

    errno = 0;
    CHECK(wiiu_pread(fd, buffer, 1, -1) == -1 && errno == EINVAL, "negative offset: errno %d", errno);
    errno = 0;
    CHECK(wiiu_pread(-1, buffer, 1, 0) == -1 && errno == EBADF, "bad descriptor: errno %d", errno);
    seeks = 0;
    failSeekAt = 3;
    errno = 0;
    CHECK(wiiu_pread(fd, buffer, 2, 0) == -1 && errno == EIO, "pread with a failed seek back: errno %d", errno);
    seeks = 0;
    errno = 0;
    CHECK(wiiu_pwrite(fd, "cd", 2, 0) == -1 && errno == EIO, "pwrite with a failed seek back: errno %d", errno);
    failSeekAt = 0;
    close(fd);
    unlink(path);
}

static pthread_mutex_t held = PTHREAD_MUTEX_INITIALIZER;

static void* release(void* argument)
{
    (void)argument;
    usleep(50000);
    pthread_mutex_unlock(&held);
    return NULL;
}

static void locks(void)
{
    pthread_mutex_t free = PTHREAD_MUTEX_INITIALIZER;
    struct timespec deadline = after(CLOCK_REALTIME, 100);
    CHECK(wiiu_pthread_mutex_timedlock(&free, &deadline) == 0, "free mutex");
    pthread_mutex_unlock(&free);

    pthread_mutex_lock(&held);
    deadline = after(CLOCK_REALTIME, 60);
    double start = seconds();
    CHECK(wiiu_pthread_mutex_timedlock(&held, &deadline) == ETIMEDOUT, "held mutex didn't time out");
    double waited = seconds() - start;
    CHECK(waited >= 0.055 && waited < 0.2, "waited %.3f s for 60 ms", waited);

    struct timespec past = { 1, 0 };
    CHECK(wiiu_pthread_mutex_timedlock(&held, &past) == ETIMEDOUT, "deadline already past");
    struct timespec bad = { 0, 2000000000L };
    CHECK(wiiu_pthread_mutex_timedlock(&held, &bad) == EINVAL, "tv_nsec out of range");

    pthread_t thread;
    pthread_create(&thread, NULL, release, NULL);
    deadline = after(CLOCK_REALTIME, 1000);
    start = seconds();
    CHECK(wiiu_pthread_mutex_timedlock(&held, &deadline) == 0, "mutex that frees in 50 ms");
    waited = seconds() - start;
    CHECK(waited >= 0.04 && waited < 0.3, "waited %.3f s for a mutex freed at 50 ms", waited);
    pthread_join(thread, NULL);
    pthread_mutex_unlock(&held);
}

static void descriptorFlags(void)
{
    CHECK(wiiu_fcntl_fd(5, F_GETFD, 0) == 0, "starts clear");
    CHECK(wiiu_fcntl_fd(5, F_SETFD, FD_CLOEXEC) == 0 && wiiu_fcntl_fd(5, F_GETFD, 0) == FD_CLOEXEC, "set");
    CHECK(wiiu_fcntl_fd(37, F_GETFD, 0) == 0, "another descriptor stays clear");
    CHECK(wiiu_fcntl_fd(5, F_SETFD, 0) == 0 && wiiu_fcntl_fd(5, F_GETFD, 0) == 0, "cleared");
    CHECK(wiiu_fcntl_fd(5000, F_SETFD, FD_CLOEXEC) == 0, "past the table, still taken");
    errno = 0;
    CHECK(wiiu_fcntl_fd(-1, F_SETFD, FD_CLOEXEC) == -1 && errno == EBADF, "a negative descriptor: errno %d", errno);
    errno = 0;
    CHECK(wiiu_fcntl_fd(5, F_GETFL, 0) == -1 && errno == EINVAL, "only the descriptor flags: errno %d", errno);
}

static void sysconfs(void)
{
    CHECK(wiiu_sysconf(_SC_PAGESIZE) == 4096, "page size");
    CHECK(wiiu_sysconf(_SC_NPROCESSORS_ONLN) == 3, "online processors");
    CHECK(wiiu_sysconf(_SC_NPROCESSORS_CONF) == 3, "configured processors");
    CHECK(wiiu_sysconf(_SC_CLK_TCK) == 100, "clock ticks");
    errno = 0;
    CHECK(wiiu_sysconf(-5) == -1 && errno == EINVAL, "unknown name: errno %d", errno);
}

static int64_t slept_ticks = -1;

static void fakeSleep(int64_t ticks)
{
    slept_ticks = ticks;
}

// wut's nanosleep stores through a NULL remainder, so the body has to take one.
static void nanosleeps(void)
{
    const uint32_t rate = 62500000;
    struct timespec request = { 2, 500000000 };
    int64_t ticks = 0;
    CHECK(wiiu_sleep_ticks(&request, rate, &ticks) == 0 && ticks == 156250000, "2.5 s is %lld ticks", (long long)ticks);
    CHECK(wiiu_nanosleep(&request, NULL, rate, fakeSleep) == 0 && slept_ticks == 156250000, "NULL remainder sleeps");
    struct timespec rest = { 7, 7 };
    CHECK(wiiu_nanosleep(&request, &rest, rate, fakeSleep) == 0 && rest.tv_sec == 0 && rest.tv_nsec == 0, "remainder is zero");
    struct timespec bad = { 0, 1000000000L };
    slept_ticks = -1;
    errno = 0;
    CHECK(wiiu_nanosleep(&bad, NULL, rate, fakeSleep) == -1 && errno == EINVAL && slept_ticks == -1, "nanoseconds out of range");
}

static void sleeps(void)
{
    struct timespec ten = { 0, 10000000 }, rest = { 9, 9 };
    double start = seconds();
    CHECK(wiiu_clock_nanosleep(CLOCK_MONOTONIC, 0, &ten, &rest) == 0, "relative sleep");
    double slept = seconds() - start;
    CHECK(slept >= 0.0095 && slept < 0.1, "slept %.4f s for 10 ms", slept);
    CHECK(wiiu_clock_nanosleep(CLOCK_REALTIME, 0, &ten, NULL) == 0, "NULL remainder");

    struct timespec until = after(CLOCK_MONOTONIC, 20);
    start = seconds();
    CHECK(wiiu_clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &until, NULL) == 0, "absolute sleep");
    slept = seconds() - start;
    CHECK(slept >= 0.015 && slept < 0.1, "absolute sleep took %.4f s for 20 ms", slept);

    until = after(CLOCK_REALTIME, 20);
    CHECK(wiiu_clock_nanosleep(CLOCK_REALTIME, TIMER_ABSTIME, &until, NULL) == 0, "absolute realtime sleep");
    start = seconds();
    CHECK(wiiu_clock_nanosleep(CLOCK_REALTIME, TIMER_ABSTIME, &until, NULL) == 0, "deadline already past");
    CHECK(seconds() - start < 0.01, "a past deadline slept");

    CHECK(wiiu_clock_nanosleep((clockid_t)-7, 0, &ten, NULL) == EINVAL, "unknown clock");
    struct timespec bad = { 0, -1 };
    CHECK(wiiu_clock_nanosleep(CLOCK_MONOTONIC, 0, &bad, NULL) == EINVAL, "negative nanoseconds");
}

int main(void)
{
    files();
    locks();
    sysconfs();
    descriptorFlags();
    sleeps();
    nanosleeps();
    if (failures) {
        fprintf(stderr, "posixcalls-test: %d failed\n", failures);
        return 1;
    }
    printf("posixcalls-test: ok\n");
    return 0;
}
