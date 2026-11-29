// The system clock for the Mac checks, in nanosecond ticks.

#pragma once

#include <stdint.h>
#include <time.h>

typedef int64_t OSTime;

#ifdef __cplusplus
// Nanoseconds a test adds to the clock to move time on without sleeping.
inline int64_t fakeSystemTimeSkew = 0;
#endif

static inline OSTime OSGetSystemTime(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
#ifdef __cplusplus
    return (OSTime)now.tv_sec * 1000000000 + now.tv_nsec + fakeSystemTimeSkew;
#else
    return (OSTime)now.tv_sec * 1000000000 + now.tv_nsec;
#endif
}

static inline int64_t OSTicksToMicroseconds(OSTime ticks)
{
    return ticks / 1000;
}

static inline int64_t OSTicksToMilliseconds(OSTime ticks)
{
    return ticks / 1000000;
}
