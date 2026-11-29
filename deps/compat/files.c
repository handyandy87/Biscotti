/*
 * Seeks past a file's end on the SD card. POSIX allows them: a read from there gets nothing, and a
 * write fills the gap with zeros first. wut's file device refuses them with EINVAL, since FSA only
 * sets a position inside a file, and SQLite makes one on every new database when it reads the
 * change counter at offset 24 of the still empty file.
 *
 * This goes in front of wut's device, fs. A seek past the end leaves the file at its real end and
 * keeps the position it was given in a small table. A read from there gets nothing, and a write
 * fills the gap first, a file opened with O_APPEND included, where POSIX would skip the fill.
 * ftruncate grows a file the same way, and keeps the position where it was, which wut's own
 * ftruncate leaves at the new length. WEBKIT_INDEXEDDB_EXTEND=0 leaves seeks past the end and a
 * growing ftruncate refused the way wut refuses them, and every new SQLite database with them,
 * IndexedDB's included. It's read at the first one.
 *
 * wut splits a read or write whose buffer isn't 64-byte aligned into up to three FSA calls: the
 * partial block in front, the whole blocks, and the tail. Here one of up to 64 KiB goes through an
 * aligned buffer of its own instead, so a page of SQLite's or a line of a log is one call, or two
 * when its length isn't a multiple of 64.
 *
 * A thread that calls wiiu_files_defer_syncs gets its fsyncs done by the SD card writer at its next
 * pass instead, and fsync returns at once. A file closed first gets no sync from it.
 * wiiu_files_fsync_here syncs at once on such a thread, for a save that replaces a file.
 *
 * Opens, renames and statvfs go through fileops.c, which steps in where wut refuses them. truncate,
 * rename and statvfs are defined here as well, so a program that only calls one of them still
 * links this file.
 */

#include "wiiucompat.h"

#include <coreinit/condition.h>
#include <coreinit/debug.h>
#include <coreinit/fastmutex.h>
#include <coreinit/mutex.h>
#include <coreinit/thread.h>
#include <errno.h>
#include <malloc.h>
#include <reent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <limits.h>
#include <sys/iosupport.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

int wiiu_fileops_open(const devoptab_t* wut, struct _reent* r, void* file, const char* path, int flags, int mode);
int wiiu_fileops_rename(const devoptab_t* wut, struct _reent* r, const char* from, const char* to);
int wiiu_fileops_statvfs(const devoptab_t* wut, struct _reent* r, const char* path, struct statvfs* buffer);

// Files that can be past their end at once. While they're all taken, a seek past the end fails
// with EINVAL the way wut's does.
#define PARKED_MAX 32

struct Parked {
    void* file;
    off_t position;
};

static const devoptab_t* wut;
static devoptab_t device;

#define STORAGE_FILES 256
static OSFastMutex storageLock;
static char storageProfile[PATH_MAX];
static char storageTotals[PATH_MAX];
static void* storageFiles[STORAGE_FILES];
static uint64_t storageGeneration;
static unsigned storageWriters;
static int storageOverflow, storageSealed;

static int storagePath(const char* path)
{
    if (!path || !storageProfile[0])
        return 0;
    if (!strncmp(path, "fs:", 3))
        path += 3;
    size_t length = strlen(storageProfile);
    if (strncmp(path, storageProfile, length) || path[length] != '/')
        return 0;
    const char* name = path + length;
    return strcmp(name, "/storage-totals.txt") && strcmp(name, "/storage-totals.txt.new");
}

static void dropStorageTotals(void)
{
    struct _reent* r = _REENT;
    void* saved = r->deviceData;
    int error = r->_errno;
    r->deviceData = wut->deviceData;
    wut->unlink_r(r, storageTotals);
    r->deviceData = saved;
    r->_errno = error;
    storageSealed = 0;
}

void wiiu_files_watch_storage(const char* profile)
{
    if (!wut)
        return;
    OSFastMutex_Lock(&storageLock);
    snprintf(storageProfile, sizeof(storageProfile), "%s", profile);
    int length = snprintf(storageTotals, sizeof(storageTotals), "%s/storage-totals.txt", profile);
    storageOverflow = length < 0 || (size_t)length >= sizeof(storageTotals);
    storageSealed = 0;
    OSFastMutex_Unlock(&storageLock);
}

uint64_t wiiu_files_storage_generation(void)
{
    if (!wut)
        return 0;
    OSFastMutex_Lock(&storageLock);
    uint64_t generation = storageGeneration;
    OSFastMutex_Unlock(&storageLock);
    return generation;
}

int wiiu_files_seal_storage_totals(uint64_t generation)
{
    if (!wut)
        return 0;
    OSFastMutex_Lock(&storageLock);
    int ok = storageProfile[0] && !storageOverflow && !storageWriters && generation == storageGeneration;
    if (ok)
        storageSealed = 1;
    else
        dropStorageTotals();
    OSFastMutex_Unlock(&storageLock);
    return ok;
}

// Every mutating call brackets its work, so a totals scan that overlaps it cannot be sealed.
static int storageBegin(void* file, int pathMatches)
{
    OSFastMutex_Lock(&storageLock);
    int watched = pathMatches;
    for (unsigned i = 0; !watched && file && i < STORAGE_FILES; ++i)
        watched = storageFiles[i] == file;
    if (watched) {
        ++storageGeneration;
        ++storageWriters;
        if (storageSealed)
            dropStorageTotals();
    }
    OSFastMutex_Unlock(&storageLock);
    return watched;
}

static void storageEnd(int watched)
{
    if (!watched)
        return;
    OSFastMutex_Lock(&storageLock);
    ++storageGeneration;
    --storageWriters;
    OSFastMutex_Unlock(&storageLock);
}

int wiiu_files_list(const char* path, int (*visit)(void*, const char*, const struct stat*), void* context)
{
    struct _reent* r = _REENT;
    int index = FindDevice(path);
    if (index < 0) {
        errno = ENODEV;
        return -1;
    }
    const devoptab_t* ops = devoptab_list[index];
    if (!ops->diropen_r || !ops->dirnext_r || !ops->dirclose_r) {
        errno = ENOSYS;
        return -1;
    }
    DIR_ITER iterator = { .device = index, .dirStruct = calloc(1, ops->dirStateSize) };
    if (!iterator.dirStruct) {
        errno = ENOMEM;
        return -1;
    }
    void* saved = r->deviceData;
    r->deviceData = ops->deviceData;
    if (!ops->diropen_r(r, &iterator, path)) {
        int error = r->_errno;
        r->deviceData = saved;
        free(iterator.dirStruct);
        errno = error;
        return -1;
    }
    int result = 0;
    for (;;) {
        char name[NAME_MAX + 1];
        struct stat info;
        r->_errno = 0;
        if (ops->dirnext_r(r, &iterator, name, &info)) {
            if (r->_errno && r->_errno != ENOENT)
                result = -1;
            break;
        }
        if (strcmp(name, ".") && strcmp(name, "..") && (result = visit(context, name, &info)))
            break;
        r->deviceData = ops->deviceData;
    }
    int error = r->_errno;
    r->deviceData = ops->deviceData;
    if (ops->dirclose_r(r, &iterator) && !result) {
        result = -1;
        error = r->_errno;
    }
    r->deviceData = saved;
    free(iterator.dirStruct);
    errno = error;
    return result;
}
static OSFastMutex lock;
static struct Parked parked[PARKED_MAX];
// Cache-line aligned, so wut hands it to FSA as it is.
static const char zeros[4096] __attribute__((aligned(64)));

#define BOUNCE_SIZE (64 * 1024)
#define BOUNCE_COUNT 4
static void* bounces[BOUNCE_COUNT];
static int bounceTaken[BOUNCE_COUNT];
static OSFastMutex bounceLock;
static volatile uint32_t bounced;

// Slots are never released, so this is the most threads that can ever ask.
#define DEFERRING_MAX 8
#define PENDING_MAX 32
static OSThread* volatile deferring[DEFERRING_MAX];
// Set by the thread in that deferring slot while it syncs with wiiu_files_fsync_here.
static volatile int syncingHere[DEFERRING_MAX];
// Files with a sync owed, the one the writer is syncing now, and whether a pass is asked for yet.
static OSMutex syncLock;
static OSCondition syncDone;
static void* pending[PENDING_MAX];
static void* syncing;
static int syncQueued;
// wut's file device reads its state out of the reent's deviceData, which the C library sets before it
// calls a device. The writer calls the device itself, so it sets the value the queuing thread had.
static void* syncDeviceData;

// Takes a file out of the table, with the position it had there. Returns 0 when it isn't in it.
static int unpark(void* file, off_t* position)
{
    int found = 0;
    OSFastMutex_Lock(&lock);
    for (int i = 0; i < PARKED_MAX; ++i) {
        if (parked[i].file == file) {
            *position = parked[i].position;
            parked[i].file = NULL;
            found = 1;
            break;
        }
    }
    OSFastMutex_Unlock(&lock);
    return found;
}

static int park(void* file, off_t position)
{
    struct Parked* entry = NULL;
    OSFastMutex_Lock(&lock);
    for (int i = 0; i < PARKED_MAX; ++i) {
        if (parked[i].file == file) {
            entry = &parked[i];
            break;
        }
        if (!parked[i].file && !entry)
            entry = &parked[i];
    }
    static int fullLogged;
    int logFull = 0;
    if (entry) {
        entry->file = file;
        entry->position = position;
    } else if (!fullLogged)
        logFull = fullLogged = 1;
    OSFastMutex_Unlock(&lock);
    if (logFull)
        OSReport("files: %u files are past their end, a seek past the end of another fails\n", (unsigned)PARKED_MAX);
    return entry != NULL;
}

// Whether a seek past the end parks the file, from WEBKIT_INDEXEDDB_EXTEND when the first one comes in.
static int extending(void)
{
    static volatile int setting = -1;
    if (setting >= 0)
        return setting;
    const char* value = getenv("WEBKIT_INDEXEDDB_EXTEND");
    int on = !value || strcmp(value, "0");
    OSFastMutex_Lock(&lock);
    int first = setting < 0;
    if (first)
        setting = on;
    OSFastMutex_Unlock(&lock);
    if (first)
        OSReport(on ? "files: a seek past a file's end parks it there, a write fills the gap with zeros\n"
                    : "files: a seek past a file's end fails, WEBKIT_INDEXEDDB_EXTEND=0\n");
    return setting;
}

static int fileSize(struct _reent* r, void* file, off_t* size)
{
    struct stat info;
    if (wut->fstat_r(r, file, &info) < 0)
        return -1;
    *size = info.st_size;
    return 0;
}

// wut's seek, and when that refuses a position past the end, parks the file there instead.
static off_t move(struct _reent* r, void* file, off_t offset, int whence)
{
    int savedErrno = r->_errno;
    off_t result = wut->seek_r(r, file, offset, whence);
    if (result >= 0 || r->_errno != EINVAL || !extending())
        return result;
    off_t size;
    if (fileSize(r, file, &size) < 0)
        return -1;
    off_t base;
    if (whence == SEEK_SET)
        base = 0;
    else if (whence == SEEK_CUR)
        base = wut->seek_r(r, file, 0, SEEK_CUR);
    else if (whence == SEEK_END)
        base = size;
    else
        base = -1;
    off_t position;
    // wut's positions are 32 bits.
    if (base < 0 || __builtin_add_overflow(base, offset, &position) || position <= size || position > UINT32_MAX
        || !park(file, position)) {
        r->_errno = EINVAL;
        return -1;
    }
    if (wut->seek_r(r, file, size, SEEK_SET) < 0) {
        unpark(file, &position);
        return -1;
    }
    r->_errno = savedErrno;
    return position;
}

// Zeros from the file's end up to position, which leaves the file at position.
static int fill(struct _reent* r, void* file, off_t position)
{
    off_t size;
    if (fileSize(r, file, &size) < 0)
        return -1;
    // Another descriptor on the same file can have written past position since.
    if (position <= size)
        return wut->seek_r(r, file, position, SEEK_SET) < 0 ? -1 : 0;
    if (wut->seek_r(r, file, size, SEEK_SET) < 0)
        return -1;
    while (size < position) {
        size_t length = position - size < (off_t)sizeof(zeros) ? (size_t)(position - size) : sizeof(zeros);
        ssize_t wrote = wut->write_r(r, file, zeros, length);
        if (wrote <= 0) {
            if (!wrote)
                r->_errno = ENOSPC;
            return -1;
        }
        size += wrote;
    }
    return 0;
}

static off_t seekFile(struct _reent* r, void* file, off_t offset, int whence)
{
    off_t was;
    int wasParked = unpark(file, &was);
    if (wasParked && whence == SEEK_CUR) {
        if (__builtin_add_overflow(was, offset, &offset)) {
            park(file, was);
            r->_errno = EOVERFLOW;
            return -1;
        }
        whence = SEEK_SET;
    }
    off_t result = move(r, file, offset, whence);
    // A seek that fails leaves the position where it was.
    if (result < 0 && wasParked)
        park(file, was);
    return result;
}

// An aligned buffer for a call that needs one, or NULL when the call can go to wut as it is.
static char* takeBounce(const char* buffer, size_t length, int* slot)
{
    if (!((uintptr_t)buffer & 63) || length <= 64 || length > BOUNCE_SIZE)
        return NULL;
    char* taken = NULL;
    OSFastMutex_Lock(&bounceLock);
    for (int i = 0; i < BOUNCE_COUNT; ++i) {
        if (bounceTaken[i])
            continue;
        if (!bounces[i])
            bounces[i] = memalign(64, BOUNCE_SIZE);
        if (bounces[i]) {
            bounceTaken[i] = 1;
            *slot = i;
            taken = bounces[i];
        }
        break;
    }
    OSFastMutex_Unlock(&bounceLock);
    if (taken)
        ++bounced;
    return taken;
}

static void giveBounce(int slot)
{
    OSFastMutex_Lock(&bounceLock);
    bounceTaken[slot] = 0;
    OSFastMutex_Unlock(&bounceLock);
}

uint32_t wiiu_files_bounced(void)
{
    return bounced;
}

static ssize_t readAligned(struct _reent* r, void* file, char* buffer, size_t length)
{
    int slot;
    char* bounce = takeBounce(buffer, length, &slot);
    if (!bounce)
        return wut->read_r(r, file, buffer, length);
    ssize_t result = wut->read_r(r, file, bounce, length);
    if (result > 0)
        memcpy(buffer, bounce, result);
    giveBounce(slot);
    return result;
}

static ssize_t writeAligned(struct _reent* r, void* file, const char* buffer, size_t length)
{
    int slot;
    char* bounce = takeBounce(buffer, length, &slot);
    if (!bounce)
        return wut->write_r(r, file, buffer, length);
    memcpy(bounce, buffer, length);
    ssize_t result = wut->write_r(r, file, bounce, length);
    giveBounce(slot);
    return result;
}

static ssize_t readFile(struct _reent* r, void* file, char* buffer, size_t length)
{
    off_t position;
    if (length && unpark(file, &position)) {
        off_t size;
        if (fileSize(r, file, &size) < 0) {
            park(file, position);
            return -1;
        }
        if (position >= size) {
            park(file, position);
            // Nothing to read, but wut still checks for a file opened write-only.
            return wut->read_r(r, file, buffer, 0);
        }
        if (wut->seek_r(r, file, position, SEEK_SET) < 0) {
            park(file, position);
            return -1;
        }
    }
    return readAligned(r, file, buffer, length);
}

static ssize_t writeFileRaw(struct _reent* r, void* file, const char* buffer, size_t length)
{
    off_t position;
    if (length && unpark(file, &position) && fill(r, file, position) < 0) {
        park(file, position);
        return -1;
    }
    return writeAligned(r, file, buffer, length);
}

static ssize_t writeFile(struct _reent* r, void* file, const char* buffer, size_t length)
{
    int watched = storageBegin(file, 0);
    ssize_t result = writeFileRaw(r, file, buffer, length);
    storageEnd(watched);
    return result;
}

static int truncateFileRaw(struct _reent* r, void* file, off_t length)
{
    if (length > UINT32_MAX) {
        r->_errno = EFBIG;
        return -1;
    }
    off_t position;
    if (!unpark(file, &position)) {
        position = wut->seek_r(r, file, 0, SEEK_CUR);
        if (position < 0)
            return -1;
    }
    off_t size;
    int result = fileSize(r, file, &size);
    if (!result) {
        if (length > size)
            result = extending() ? fill(r, file, length) : wut->ftruncate_r(r, file, length);
        else {
            result = wut->ftruncate_r(r, file, length);
            // wut leaves FSA's position at length and its own where it was. Seeking to length
            // puts both there, before the seek back.
            if (!result && wut->seek_r(r, file, length, SEEK_SET) < 0)
                result = -1;
        }
    }
    int savedErrno = r->_errno;
    move(r, file, position, SEEK_SET);
    r->_errno = savedErrno;
    return result;
}

static int truncateFile(struct _reent* r, void* file, off_t length)
{
    int watched = storageBegin(file, 0);
    int result = truncateFileRaw(r, file, length);
    storageEnd(watched);
    return result;
}

// The calling thread's deferring slot, or -1.
static int deferringSlot(void)
{
    OSThread* self = OSGetCurrentThread();
    for (int i = 0; i < DEFERRING_MAX; ++i) {
        if (deferring[i] == self)
            return i;
    }
    return -1;
}

static int deferring_(void)
{
    int slot = deferringSlot();
    return slot >= 0 && !syncingHere[slot];
}

static int defers(void)
{
    return deferringSlot() >= 0;
}

void wiiu_files_defer_syncs(void)
{
    wiiu_writer_no_wait_check(defers);
    if (deferring_())
        return;
    OSLockMutex(&syncLock);
    for (int i = 0; i < DEFERRING_MAX; ++i) {
        if (!deferring[i]) {
            deferring[i] = OSGetCurrentThread();
            break;
        }
    }
    OSUnlockMutex(&syncLock);
}

// On the writer: every owed sync, one file at a time, with the lock let go during each.
static void syncPending(void* unused)
{
    (void)unused;
    OSLockMutex(&syncLock);
    syncQueued = 0;
    for (int i = 0; i < PENDING_MAX; ++i) {
        if (!pending[i])
            continue;
        syncing = pending[i];
        pending[i] = NULL;
        void* deviceData = syncDeviceData;
        OSUnlockMutex(&syncLock);
        struct _reent* reent = _REENT;
        void* saved = reent->deviceData;
        reent->deviceData = deviceData;
        wut->fsync_r(reent, syncing);
        reent->deviceData = saved;
        OSLockMutex(&syncLock);
        syncing = NULL;
        OSSignalCond(&syncDone);
    }
    OSUnlockMutex(&syncLock);
}

int wiiu_files_fsync_here(int fd)
{
    int slot = deferringSlot();
    if (slot >= 0)
        syncingHere[slot] = 1;
    int result = fsync(fd);
    if (slot >= 0)
        syncingHere[slot] = 0;
    return result;
}

static int syncFile(struct _reent* r, void* file)
{
    if (!deferring_())
        return wut->fsync_r(r, file);
    int queue = 0;
    int full = 1;
    OSLockMutex(&syncLock);
    syncDeviceData = r->deviceData;
    for (int i = 0; i < PENDING_MAX; ++i) {
        if (pending[i] == file) {
            full = 0;
            break;
        }
    }
    for (int i = 0; full && i < PENDING_MAX; ++i) {
        if (!pending[i]) {
            pending[i] = file;
            full = 0;
        }
    }
    if (!full && !syncQueued)
        queue = syncQueued = 1;
    OSUnlockMutex(&syncLock);
    if (full)
        return wut->fsync_r(r, file);
    if (queue)
        wiiu_writer_call_as("sync", syncPending, NULL);
    return 0;
}

static int closeFile(struct _reent* r, void* file)
{
    off_t position;
    unpark(file, &position);
    OSLockMutex(&syncLock);
    for (int i = 0; i < PENDING_MAX; ++i) {
        if (pending[i] == file)
            pending[i] = NULL;
    }
    // The writer holds the file only while it syncs it.
    while (syncing == file)
        OSWaitCond(&syncDone, &syncLock);
    OSUnlockMutex(&syncLock);
    int result = wut->close_r(r, file);
    OSFastMutex_Lock(&storageLock);
    for (unsigned i = 0; i < STORAGE_FILES; ++i) {
        if (storageFiles[i] == file)
            storageFiles[i] = NULL;
    }
    OSFastMutex_Unlock(&storageLock);
    return result;
}

static int openFile(struct _reent* r, void* file, const char* path, int flags, int mode)
{
    int matches = storagePath(path);
    int watched = storageBegin(NULL, matches && (flags & (O_CREAT | O_TRUNC)));
    int result = wiiu_fileops_open(wut, r, file, path, flags, mode);
    if (matches && result >= 0 && (flags & O_ACCMODE) != O_RDONLY) {
        OSFastMutex_Lock(&storageLock);
        unsigned i = 0;
        while (i < STORAGE_FILES && storageFiles[i])
            ++i;
        if (i < STORAGE_FILES)
            storageFiles[i] = file;
        else {
            storageOverflow = 1;
            if (storageSealed)
                dropStorageTotals();
        }
        OSFastMutex_Unlock(&storageLock);
    }
    storageEnd(watched);
    return result;
}

static int renameFile(struct _reent* r, const char* from, const char* to)
{
    int fromStorage = storagePath(from), toStorage = storagePath(to);
    int watched = storageBegin(NULL, fromStorage || toStorage);
    int result = wiiu_fileops_rename(wut, r, from, to);
    if (!result && toStorage && !fromStorage) {
        // An imported file may have a writable handle opened outside the watched profile.
        OSFastMutex_Lock(&storageLock);
        storageOverflow = 1;
        OSFastMutex_Unlock(&storageLock);
    }
    storageEnd(watched);
    return result;
}

static int unlinkFile(struct _reent* r, const char* path)
{
    int watched = storageBegin(NULL, storagePath(path));
    int result = wut->unlink_r(r, path);
    storageEnd(watched);
    return result;
}

static int statvfsFile(struct _reent* r, const char* path, struct statvfs* buffer)
{
    return wiiu_fileops_statvfs(wut, r, path, buffer);
}

// wut registers fs before main, and main runs the constructors. A file opened before this runs
// needs nothing from it until it's past its end, so it's covered from then on too.
__attribute__((constructor)) static void wrapDevice(void)
{
    int index = FindDevice("fs:");
    if (index < 0)
        return;
    const devoptab_t* found = devoptab_list[index];
    if (!found->seek_r || !found->read_r || !found->write_r || !found->fstat_r || !found->ftruncate_r || !found->close_r
        || !found->fsync_r || !found->open_r || !found->stat_r || !found->rename_r || !found->unlink_r)
        return;
    OSFastMutex_Init(&lock, "files past their end");
    OSFastMutex_Init(&bounceLock, "aligned file buffers");
    OSFastMutex_Init(&storageLock, "storage totals");
    OSInitMutex(&syncLock);
    OSInitCond(&syncDone);
    wut = found;
    device = *found;
    device.seek_r = seekFile;
    device.read_r = readFile;
    device.write_r = writeFile;
    device.ftruncate_r = truncateFile;
    device.close_r = closeFile;
    device.fsync_r = syncFile;
    device.open_r = openFile;
    device.rename_r = renameFile;
    device.unlink_r = unlinkFile;
    device.statvfs_r = statvfsFile;
    devoptab_list[index] = &device;
}

// newlib's own lseek, unchanged. Defining it here makes anything that seeks link this file, and
// with it the constructor above.
off_t lseek(int fd, off_t offset, int whence)
{
    return _lseek_r(_REENT, fd, offset, whence);
}

// newlib's truncate opens O_WRONLY on the device itself. This one goes through open and ftruncate,
// so growing a file fills it the way ftruncate does.
int truncate(const char* path, off_t length)
{
    int fd = open(path, O_WRONLY);
    if (fd < 0)
        return -1;
    int result = ftruncate(fd, length);
    int error = errno;
    close(fd);
    errno = error;
    return result;
}

// newlib's rename and statvfs, unchanged, here for the same reason as lseek.
int rename(const char* from, const char* to)
{
    return _rename_r(_REENT, from, to);
}

int statvfs(const char* path, struct statvfs* buffer)
{
    struct _reent* r = _REENT;
    int index = FindDevice(path);
    if (index < 0 || !devoptab_list[index]->statvfs_r) {
        r->_errno = ENOSYS;
        return -1;
    }
    r->deviceData = devoptab_list[index]->deviceData;
    return devoptab_list[index]->statvfs_r(r, path, buffer);
}
