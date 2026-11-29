/*
 * pthread_mutex_timedlock, pread, pwrite, sysconf and clock_nanosleep, which newlib declares and
 * wut doesn't define, and fcntl, which wut has only for a socket's O_NONBLOCK.
 *
 * Each call's body is a wiiu_ function so the Mac test can run it; the POSIX names are only
 * defined for the console, where nothing else has them.
 *
 * - timedlock polls pthread_mutex_trylock every millisecond, so it wakes up to 1 ms after the
 *   mutex frees.
 * - pread and pwrite move the file position and put it back, under one lock shared by all of
 *   them. A plain read or write on the same descriptor from another thread in between still
 *   sees the moved position. When putting it back fails they return -1 with that seek's errno,
 *   even after the read or write went through.
 * - clock_nanosleep goes through nanosleep with a real remainder.
 * - __wut_nanosleep, which newlib's nanosleep and usleep end in, replaces wut's. wut's stores the
 *   remainder without checking for NULL. The sleep is the same OSSleepTicks over the timer clock
 *   (bus clock / 4), and the remainder is always zero since nothing interrupts it.
 * - fcntl keeps wut's F_GETFL and F_SETFL for sockets and adds F_GETFD and F_SETFD for any
 *   descriptor. Nothing execs on the console, so FD_CLOEXEC is only kept and read back, for the
 *   first 1024 descriptors. A closed descriptor's flag stays until it's set again.
 */

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#ifndef TIMER_ABSTIME
#define TIMER_ABSTIME 1
#endif

static pthread_mutex_t positionLock = PTHREAD_MUTEX_INITIALIZER;

static ssize_t atOffset(int fd, void* buffer, const void* data, size_t length, off_t offset)
{
    if (offset < 0) {
        errno = EINVAL;
        return -1;
    }
    pthread_mutex_lock(&positionLock);
    off_t saved = lseek(fd, 0, SEEK_CUR);
    ssize_t done = -1;
    if (saved >= 0 && lseek(fd, offset, SEEK_SET) >= 0) {
        done = buffer ? read(fd, buffer, length) : write(fd, data, length);
        int error = errno;
        if (lseek(fd, saved, SEEK_SET) < 0)
            done = -1;
        else
            errno = error;
    }
    pthread_mutex_unlock(&positionLock);
    return done;
}

ssize_t wiiu_pread(int fd, void* buffer, size_t length, off_t offset)
{
    return atOffset(fd, buffer, NULL, length, offset);
}

ssize_t wiiu_pwrite(int fd, const void* data, size_t length, off_t offset)
{
    return atOffset(fd, NULL, data, length, offset);
}

int wiiu_pthread_mutex_timedlock(pthread_mutex_t* mutex, const struct timespec* deadline)
{
    int result = pthread_mutex_trylock(mutex);
    if (result != EBUSY)
        return result;
    if (deadline->tv_nsec < 0 || deadline->tv_nsec >= 1000000000L)
        return EINVAL;
    for (;;) {
        struct timespec now, tick = { 0, 1000000 };
        clock_gettime(CLOCK_REALTIME, &now);
        if (now.tv_sec > deadline->tv_sec || (now.tv_sec == deadline->tv_sec && now.tv_nsec >= deadline->tv_nsec))
            return ETIMEDOUT;
        nanosleep(&tick, &tick);
        result = pthread_mutex_trylock(mutex);
        if (result != EBUSY)
            return result;
    }
}

// What Cafe OS has: three cores, 4 KiB pages. Anything else asks for a limit nothing here keeps.
long wiiu_sysconf(int name)
{
    switch (name) {
    case _SC_PAGESIZE:
        return 4096;
    case _SC_NPROCESSORS_CONF:
    case _SC_NPROCESSORS_ONLN:
        return 3;
    case _SC_CLK_TCK:
        return 100;
    default:
        errno = EINVAL;
        return -1;
    }
}

// Returns the error number, not -1.
int wiiu_clock_nanosleep(clockid_t clock, int flags, const struct timespec* request, struct timespec* remain)
{
    if (clock != CLOCK_REALTIME && clock != CLOCK_MONOTONIC)
        return EINVAL;
    if (request->tv_sec < 0 || request->tv_nsec < 0 || request->tv_nsec >= 1000000000L)
        return EINVAL;
    struct timespec left = *request;
    if (flags & TIMER_ABSTIME) {
        struct timespec now;
        if (clock_gettime(clock, &now))
            return EINVAL;
        left.tv_sec -= now.tv_sec;
        left.tv_nsec -= now.tv_nsec;
        if (left.tv_nsec < 0) {
            left.tv_nsec += 1000000000L;
            --left.tv_sec;
        }
        if (left.tv_sec < 0)
            return 0;
    }
    struct timespec rest = { 0, 0 };
    if (nanosleep(&left, &rest)) {
        if (remain && !(flags & TIMER_ABSTIME))
            *remain = rest;
        return errno;
    }
    return 0;
}

// Timer ticks for a request at the given tick rate. EINVAL for a negative field or nanoseconds
// out of range.
int wiiu_sleep_ticks(const struct timespec* request, uint32_t tickRate, int64_t* ticks)
{
    if (request->tv_sec < 0 || request->tv_nsec < 0 || request->tv_nsec >= 1000000000L)
        return EINVAL;
    *ticks = (int64_t)request->tv_sec * tickRate + (int64_t)request->tv_nsec * tickRate / 1000000000;
    return 0;
}

// nanosleep over a sleep function, with the remainder optional.
int wiiu_nanosleep(const struct timespec* request, struct timespec* remain, uint32_t tickRate, void (*sleepTicks)(int64_t))
{
    int64_t ticks;
    if (wiiu_sleep_ticks(request, tickRate, &ticks)) {
        errno = EINVAL;
        return -1;
    }
    sleepTicks(ticks);
    if (remain) {
        remain->tv_sec = 0;
        remain->tv_nsec = 0;
    }
    return 0;
}

#define FLAGGED_MAX 1024
static uint32_t closeOnExec[FLAGGED_MAX / 32];

// F_GETFD and F_SETFD. -1 with errno set, as fcntl returns them.
int wiiu_fcntl_fd(int fd, int command, int value)
{
    if (fd < 0) {
        errno = EBADF;
        return -1;
    }
    uint32_t bit = fd < FLAGGED_MAX ? 1u << (fd % 32) : 0;
    uint32_t* word = &closeOnExec[fd < FLAGGED_MAX ? fd / 32 : 0];
    if (command == F_GETFD)
        return __atomic_load_n(word, __ATOMIC_RELAXED) & bit ? FD_CLOEXEC : 0;
    if (command != F_SETFD) {
        errno = EINVAL;
        return -1;
    }
    if (value & FD_CLOEXEC)
        __atomic_fetch_or(word, bit, __ATOMIC_RELAXED);
    else
        __atomic_fetch_and(word, ~bit, __ATOMIC_RELAXED);
    return 0;
}

#ifdef __WIIU__
#include <reent.h>
#include <sys/socket.h>
#include <coreinit/systeminfo.h>
#include <coreinit/thread.h>

// wut's socket layer, which it exports for its own fcntl.
int __wut_get_nsysnet_fd(int fd);
int __wut_get_nsysnet_result(struct _reent* r, int rc);
int __rplwrap_setsockopt(int sockfd, int level, int optname, const void* optval, socklen_t optlen);
int __rplwrap_getsockopt(int sockfd, int level, int optname, void* optval, socklen_t* optlen);

// wut's fcntl with F_GETFD and F_SETFD added. It goes in the place of wut's, which is one archive
// member with nothing else in it.
int fcntl(int fd, int command, ...)
{
    if (command == F_GETFD)
        return wiiu_fcntl_fd(fd, command, 0);
    if (command == F_SETFD) {
        va_list args;
        va_start(args, command);
        int value = va_arg(args, int);
        va_end(args);
        return wiiu_fcntl_fd(fd, command, value);
    }
    if (command != F_GETFL && command != F_SETFL) {
        errno = EOPNOTSUPP;
        return -1;
    }
    int handle = __wut_get_nsysnet_fd(fd);
    if (handle == -1)
        return -1;
    int nonblock;
    socklen_t length = sizeof(nonblock);
    if (command == F_SETFL) {
        va_list args;
        va_start(args, command);
        int flags = va_arg(args, int);
        va_end(args);
        nonblock = !!(flags & O_NONBLOCK);
        return __wut_get_nsysnet_result(NULL, __rplwrap_setsockopt(handle, SOL_SOCKET, SO_NONBLOCK, &nonblock, length));
    }
    int rc = __rplwrap_getsockopt(handle, SOL_SOCKET, SO_NONBLOCK, &nonblock, &length);
    if (rc == -1)
        return __wut_get_nsysnet_result(NULL, rc);
    return nonblock ? O_NONBLOCK : 0;
}

static void sleepTicks(int64_t ticks)
{
    OSSleepTicks(ticks);
}

// Takes wut's place; it's one archive member with nothing else in it.
int __wut_nanosleep(const struct timespec* request, struct timespec* remain)
{
    return wiiu_nanosleep(request, remain, OSGetSystemInfo()->busClockSpeed / 4, sleepTicks);
}

ssize_t pread(int fd, void* buffer, size_t length, off_t offset)
{
    return wiiu_pread(fd, buffer, length, offset);
}

ssize_t pwrite(int fd, const void* data, size_t length, off_t offset)
{
    return wiiu_pwrite(fd, data, length, offset);
}

int pthread_mutex_timedlock(pthread_mutex_t* mutex, const struct timespec* deadline)
{
    return wiiu_pthread_mutex_timedlock(mutex, deadline);
}

long sysconf(int name)
{
    return wiiu_sysconf(name);
}

int clock_nanosleep(clockid_t clock, int flags, const struct timespec* request, struct timespec* remain)
{
    return wiiu_clock_nanosleep(clock, flags, request, remain);
}
#endif
