// coreinit's condition on a pthread condition, for files.c on the Mac.
#pragma once

#include <coreinit/mutex.h>
#include <pthread.h>

typedef struct {
    pthread_cond_t condition;
} OSCondition;

static inline void OSInitCond(OSCondition* c) { pthread_cond_init(&c->condition, NULL); }
static inline void OSWaitCond(OSCondition* c, OSMutex* m) { pthread_cond_wait(&c->condition, &m->mutex); }
static inline void OSSignalCond(OSCondition* c) { pthread_cond_broadcast(&c->condition); }
