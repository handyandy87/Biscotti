// coreinit's mutex on a recursive pthread mutex, for files.c on the Mac.
#pragma once

#include <pthread.h>

typedef struct {
    pthread_mutex_t mutex;
} OSMutex;

static inline void OSInitMutex(OSMutex* m)
{
    pthread_mutexattr_t attributes;
    pthread_mutexattr_init(&attributes);
    pthread_mutexattr_settype(&attributes, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&m->mutex, &attributes);
    pthread_mutexattr_destroy(&attributes);
}
static inline void OSLockMutex(OSMutex* m) { pthread_mutex_lock(&m->mutex); }
static inline void OSUnlockMutex(OSMutex* m) { pthread_mutex_unlock(&m->mutex); }
