/*
 * access() for files that don't come and go while the app runs, the fonts above all. cairo checks a
 * font's file every time it makes a face from a fontconfig pattern, and on the SD card each check is
 * a round trip to IOSU behind whatever else the card is doing. Here the first answer for a path and
 * mode is kept for the life of the process, a no included, and every later check gets it from
 * memory, unless the no was a card error rather than a missing file. The engine puts the console's fonts in at startup, since it has just written or found
 * them.
 *
 * Only for paths that stay put: a file the app writes, removes or renames goes to access() itself.
 *
 * Builds on the Mac too, with pthreads, for the test in compat/test.
 */

#include "wiiucompat.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifdef __WIIU__
#include <coreinit/fastmutex.h>
typedef OSFastMutex Lock;
static Lock tableLock;
static void lock(void) { OSFastMutex_Lock(&tableLock); }
static void unlock(void) { OSFastMutex_Unlock(&tableLock); }
__attribute__((constructor)) static void initializeLock(void)
{
    OSFastMutex_Init(&tableLock, "access kept");
}
#else
#include <pthread.h>
static pthread_mutex_t tableLock = PTHREAD_MUTEX_INITIALIZER;
static void lock(void) { pthread_mutex_lock(&tableLock); }
static void unlock(void) { pthread_mutex_unlock(&tableLock); }
#endif

// Paths kept. A page's fonts are a handful of files, so past this the rest just go to access().
#define KEPT_MAX 64

struct Kept {
    char* path;
    int mode;
    int result;
    int error;
};

static struct Kept kept[KEPT_MAX];
static unsigned keptCount;
// Under the lock.
static uint32_t asked;
static uint32_t checked;
static int (*check)(const char*, int) = access;

void wiiu_access_hook(int (*hook)(const char*, int))
{
    check = hook ? hook : access;
}

static struct Kept* find(const char* path, int mode)
{
    for (unsigned i = 0; i < keptCount; ++i) {
        if (kept[i].mode == mode && !strcmp(kept[i].path, path))
            return &kept[i];
    }
    return NULL;
}

// With the lock held. Returns 0 when the table is full or out of memory.
static int keep(const char* path, int mode, int result, int error)
{
    struct Kept* entry = find(path, mode);
    if (!entry) {
        if (keptCount == KEPT_MAX)
            return 0;
        size_t length = strlen(path) + 1;
        char* copy = malloc(length);
        if (!copy)
            return 0;
        memcpy(copy, path, length);
        entry = &kept[keptCount++];
        entry->path = copy;
        entry->mode = mode;
    }
    entry->result = result;
    entry->error = error;
    return 1;
}

void wiiu_access_keep(const char* path, int mode, int result)
{
    lock();
    keep(path, mode, result ? -1 : 0, result ? ENOENT : 0);
    unlock();
}

int wiiu_access_kept(const char* path, int mode)
{
    lock();
    ++asked;
    struct Kept* entry = find(path, mode);
    if (entry) {
        int result = entry->result;
        int error = entry->error;
        unlock();
        if (result)
            errno = error;
        return result;
    }
    ++checked;
    unlock();
    // Asked with the lock free, so a slow card holds up no other thread's check. Two threads asking
    // for the same new path both go to the card once.
    int result = check(path, mode);
    int error = result ? errno : 0;
    // A card error or a lack of memory can pass, so only a yes or a missing file is kept.
    if (!result || error == ENOENT || error == ENOTDIR) {
        lock();
        keep(path, mode, result, error);
        unlock();
    }
    if (result)
        errno = error;
    return result;
}

void wiiu_access_counts(uint32_t* askedSoFar, uint32_t* checkedSoFar)
{
    lock();
    *askedSoFar = asked;
    *checkedSoFar = checked;
    unlock();
}
