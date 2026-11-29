// coreinit's thread slots and cleanup callback for threadkeys.c on the Mac, for one thread.
#pragma once

typedef struct OSThread OSThread;
typedef void (*OSThreadCleanupCallbackFn)(OSThread* thread, void* stack);

#define OS_THREAD_SPECIFIC_13 13

extern void* fakeThreadSpecific[16];
extern OSThreadCleanupCallbackFn fakeThreadCleanup;

static inline OSThread* OSGetCurrentThread(void) { return (OSThread*)fakeThreadSpecific; }
static inline void* OSGetThreadSpecific(int id) { return fakeThreadSpecific[id]; }
static inline void OSSetThreadSpecific(int id, void* value) { fakeThreadSpecific[id] = value; }

static inline OSThreadCleanupCallbackFn OSSetThreadCleanupCallback(OSThread* thread, OSThreadCleanupCallbackFn callback)
{
    (void)thread;
    OSThreadCleanupCallbackFn previous = fakeThreadCleanup;
    fakeThreadCleanup = callback;
    return previous;
}
