// coreinit's current thread as the pthread, for files.c on the Mac.
#pragma once

#include <pthread.h>

typedef struct OSThread OSThread;

static inline OSThread* OSGetCurrentThread(void) { return (OSThread*)pthread_self(); }
