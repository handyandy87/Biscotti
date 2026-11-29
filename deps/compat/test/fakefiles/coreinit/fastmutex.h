// coreinit's fast mutex on a pthread mutex, for files.c on the Mac.
#pragma once

#include <pthread.h>

typedef struct {
    pthread_mutex_t mutex;
} OSFastMutex;

static inline void OSFastMutex_Init(OSFastMutex* m, const char* name)
{
    (void)name;
    pthread_mutex_init(&m->mutex, NULL);
}
static inline void OSFastMutex_Lock(OSFastMutex* m) { pthread_mutex_lock(&m->mutex); }
static inline void OSFastMutex_Unlock(OSFastMutex* m) { pthread_mutex_unlock(&m->mutex); }
