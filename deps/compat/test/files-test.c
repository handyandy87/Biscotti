/*
 * files.c on the Mac, over a fake of wut's file device that refuses what wut refuses: a seek past a
 * file's end, and an ftruncate that grows one. Its ftruncate also leaves the file's position at the
 * new length while its own offset stays where it was, and a seek to that offset changes nothing, the
 * way wut's does. Its files are real ones in a temporary folder.
 *
 * Then SQLite runs on files.c through a VFS that makes the calls SQLite's unix VFS makes on the
 * console, which has no pread: a seek and a read or write, ftruncate, fstat and fsync. Each rollback
 * journal mode, with synchronous full and off, makes a new database, fills it, changes it and reads
 * it back after a reopen.
 *
 * "files-test off", run with WEBKIT_INDEXEDDB_EXTEND=0, checks that the same seeks fail and that a
 * new database fails with SQLite's 266, the disk I/O error IndexedDB showed on the console.
 */

#include <errno.h>
#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <reent.h>
#include <sqlite3.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/iosupport.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

// files.c defines newlib's lseek, truncate, rename and statvfs, which would stand in for the Mac's.
#define lseek(fd, offset, whence) files_lseek(fd, offset, whence)
#define truncate(path, length) files_truncate(path, length)
#define rename(from, to) files_rename(from, to)
#define statvfs(path, buffer) files_statvfs(path, buffer)
#define fsync(fd) files_fsync(fd)
static int files_fsync(int fd);
#include "../files.c"
#undef lseek
#undef truncate
#undef rename
#undef statvfs
#undef fsync

static int failures;

#define CHECK(condition, ...)                                    \
    do {                                                         \
        if (!(condition)) {                                      \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
            fprintf(stderr, __VA_ARGS__);                        \
            fputc('\n', stderr);                                 \
            ++failures;                                          \
        }                                                        \
    } while (0)

static char logged[16384];

void OSReport(const char* format, ...)
{
    size_t used = strlen(logged);
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(logged + used, sizeof(logged) - used, format, arguments);
    va_end(arguments);
}

static struct _reent reent;

struct _reent* testReent(void)
{
    return &reent;
}

off_t _lseek_r(struct _reent* r, int fd, off_t offset, int whence)
{
    (void)fd, (void)offset, (void)whence;
    r->_errno = ENOSYS;
    return -1;
}

int _rename_r(struct _reent* r, const char* from, const char* to)
{
    (void)from, (void)to;
    r->_errno = ENOSYS;
    return -1;
}

static int writerCalls;
// While set, a writer call is counted and left for the test to run.
static int holdWriterCalls;
static void (*heldWork)(void*);

void wiiu_writer_call_as(const char* name, void (*work)(void*), void* context)
{
    (void)name;
    ++writerCalls;
    if (holdWriterCalls) {
        heldWork = work;
        return;
    }
    work(context);
}

static int (*noWaitCheck)(void);

void wiiu_writer_no_wait_check(int (*check)(void))
{
    noWaitCheck = check;
}

// wut's file struct: the descriptor stands in for FSA's handle and position, offset is wut's own.
struct FakeFile {
    int fd;
    off_t offset;
};

static int writeCalls, refusedSeeks;
static off_t widestGap;
static pthread_mutex_t writeGate = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t writeReady = PTHREAD_COND_INITIALIZER;
static int blockWrite, writeEntered;

static int fail(struct _reent* r)
{
    r->_errno = errno;
    return -1;
}

static int fakeOpen(struct _reent* r, void* file, const char* path, int flags, int mode)
{
    struct FakeFile* fake = file;
    fake->fd = open(path, flags, mode);
    fake->offset = 0;
    return fake->fd < 0 ? fail(r) : 0;
}

static int fakeClose(struct _reent* r, void* file)
{
    return close(((struct FakeFile*)file)->fd) ? fail(r) : 0;
}

static ssize_t fakeWrite(struct _reent* r, void* file, const char* buffer, size_t length)
{
    pthread_mutex_lock(&writeGate);
    if (blockWrite) {
        writeEntered = 1;
        pthread_cond_broadcast(&writeReady);
        while (blockWrite)
            pthread_cond_wait(&writeReady, &writeGate);
    }
    pthread_mutex_unlock(&writeGate);
    struct FakeFile* fake = file;
    ++writeCalls;
    ssize_t wrote = write(fake->fd, buffer, length);
    if (wrote < 0)
        return fail(r);
    fake->offset += wrote;
    return wrote;
}

static ssize_t fakeRead(struct _reent* r, void* file, char* buffer, size_t length)
{
    struct FakeFile* fake = file;
    ssize_t got = read(fake->fd, buffer, length);
    if (got < 0)
        return fail(r);
    fake->offset += got;
    return got;
}

static off_t fakeSeek(struct _reent* r, void* file, off_t offset, int whence)
{
    struct FakeFile* fake = file;
    struct stat info;
    if (fstat(fake->fd, &info))
        return fail(r);
    off_t base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? fake->offset : info.st_size;
    off_t target = base + offset;
    if (target < 0 || target > info.st_size) {
        ++refusedSeeks;
        if (target - info.st_size > widestGap)
            widestGap = target - info.st_size;
        r->_errno = EINVAL;
        return -1;
    }
    if (target == fake->offset)
        return target;
    if (lseek(fake->fd, target, SEEK_SET) < 0)
        return fail(r);
    fake->offset = target;
    return target;
}

static int fakeFstat(struct _reent* r, void* file, struct stat* info)
{
    return fstat(((struct FakeFile*)file)->fd, info) ? fail(r) : 0;
}

static int fakeFtruncate(struct _reent* r, void* file, off_t length)
{
    struct FakeFile* fake = file;
    struct stat info;
    if (fstat(fake->fd, &info))
        return fail(r);
    if (length > info.st_size) {
        r->_errno = EINVAL;
        return -1;
    }
    if (lseek(fake->fd, length, SEEK_SET) < 0 || ftruncate(fake->fd, length))
        return fail(r);
    return 0;
}

static int fakeSyncs;

static int fakeFsync(struct _reent* r, void* file)
{
    ++fakeSyncs;
    return fsync(((struct FakeFile*)file)->fd) ? fail(r) : 0;
}

static int fakeStat(struct _reent* r, const char* path, struct stat* info)
{
    return stat(path, info) ? fail(r) : 0;
}

static int listedEntries;

struct FakeDirectory {
    DIR* dir;
    char path[1024];
};

static DIR_ITER* fakeDirOpen(struct _reent* r, DIR_ITER* iterator, const char* path)
{
    struct FakeDirectory* state = iterator->dirStruct;
    snprintf(state->path, sizeof(state->path), "%s", path + 3);
    state->dir = opendir(state->path);
    if (!state->dir) {
        fail(r);
        return NULL;
    }
    return iterator;
}

static int fakeDirNext(struct _reent* r, DIR_ITER* iterator, char* name, struct stat* info)
{
    struct FakeDirectory* state = iterator->dirStruct;
    struct dirent* entry = readdir(state->dir);
    if (!entry) {
        r->_errno = ENOENT;
        return -1;
    }
    strcpy(name, entry->d_name);
    char path[2048];
    snprintf(path, sizeof(path), "%s/%s", state->path, name);
    return lstat(path, info) ? fail(r) : 0;
}

static int fakeDirClose(struct _reent* r, DIR_ITER* iterator)
{
    return closedir(((struct FakeDirectory*)iterator->dirStruct)->dir) ? fail(r) : 0;
}

static int listed(void* context, const char* name, const struct stat* info)
{
    (void)name;
    CHECK(S_ISREG(info->st_mode) || S_ISDIR(info->st_mode), "listing supplies metadata");
    ++listedEntries;
    return *(int*)context;
}

static int fakeUnlink(struct _reent* r, const char* path)
{
    return unlink(path) ? fail(r) : 0;
}

static int fakeRename(struct _reent* r, const char* from, const char* to)
{
    return rename(from, to) ? fail(r) : 0;
}

static const devoptab_t fakeWut = {
    .name = "fs",
    .structSize = sizeof(struct FakeFile),
    .open_r = fakeOpen,
    .close_r = fakeClose,
    .write_r = fakeWrite,
    .read_r = fakeRead,
    .seek_r = fakeSeek,
    .fstat_r = fakeFstat,
    .stat_r = fakeStat,
    .unlink_r = fakeUnlink,
    .rename_r = fakeRename,
    .ftruncate_r = fakeFtruncate,
    .fsync_r = fakeFsync,
    .dirStateSize = sizeof(struct FakeDirectory),
    .diropen_r = fakeDirOpen,
    .dirnext_r = fakeDirNext,
    .dirclose_r = fakeDirClose,
};

const devoptab_t* devoptab_list[] = { &fakeWut };

int FindDevice(const char* name)
{
    return strncmp(name, "fs:", 3) ? -1 : 0;
}

int wiiu_fileops_open(const devoptab_t* device, struct _reent* r, void* file, const char* path, int flags, int mode)
{
    return device->open_r(r, file, path, flags, mode);
}

int wiiu_fileops_rename(const devoptab_t* device, struct _reent* r, const char* from, const char* to)
{
    return device->rename_r(r, from, to);
}

int wiiu_fileops_statvfs(const devoptab_t* device, struct _reent* r, const char* path, struct statvfs* buffer)
{
    (void)device, (void)path, (void)buffer;
    r->_errno = ENOSYS;
    return -1;
}

static char folder[256];

static const char* at(const char* name)
{
    static char paths[4][512];
    static int next;
    char* path = paths[next++ % 4];
    snprintf(path, 512, "%s/%s", folder, name);
    return path;
}

static long sizeOf(const char* name)
{
    struct stat info;
    return stat(at(name), &info) ? -1 : (long)info.st_size;
}

// The wrapped device, the one newlib's calls reach.
static const devoptab_t* sd(void)
{
    return devoptab_list[0];
}

static int openOn(struct FakeFile* file, const char* name, int flags)
{
    return sd()->open_r(&reent, file, at(name), flags, 0644);
}

static void putTotals(void)
{
    FILE* file = fopen(at("watch/storage-totals.txt"), "wb");
    CHECK(file, "totals file opens");
    if (file) {
        fputs("totals", file);
        fclose(file);
    }
}

static void* lateStorageWrite(void* context)
{
    struct _reent local = { 0 };
    CHECK(sd()->write_r(&local, context, "later", 5) == 5, "late writer finishes");
    return NULL;
}

static void storageTotalsTest(void)
{
    mkdir(at("watch"), 0777);
    wiiu_files_watch_storage(at("watch"));
    struct FakeFile file;
    CHECK(!openOn(&file, "watch/database", O_RDWR | O_CREAT), "watched database opens");
    uint64_t generation = wiiu_files_storage_generation();
    putTotals();
    CHECK(wiiu_files_seal_storage_totals(generation), "unchanged totals seal");
    CHECK(sd()->write_r(&reent, &file, "record", 6) == 6, "watched write works");
    CHECK(sizeOf("watch/storage-totals.txt") == -1, "a late write invalidates sealed totals");
    putTotals();
    CHECK(!wiiu_files_seal_storage_totals(generation) && sizeOf("watch/storage-totals.txt") == -1,
        "a write during the survey prevents sealing");
    putTotals();
    CHECK(wiiu_files_seal_storage_totals(wiiu_files_storage_generation()), "new totals seal");
    CHECK(!sd()->ftruncate_r(&reent, &file, 2) && sizeOf("watch/storage-totals.txt") == -1,
        "a late truncate invalidates totals");
    pthread_mutex_lock(&writeGate);
    blockWrite = 1;
    writeEntered = 0;
    pthread_t writer;
    int started = !pthread_create(&writer, NULL, lateStorageWrite, &file);
    CHECK(started, "late writer starts");
    if (started) {
        while (!writeEntered)
            pthread_cond_wait(&writeReady, &writeGate);
        generation = wiiu_files_storage_generation();
        putTotals();
        CHECK(!wiiu_files_seal_storage_totals(generation) && sizeOf("watch/storage-totals.txt") == -1,
            "a write already in flight prevents sealing");
    }
    blockWrite = 0;
    pthread_cond_broadcast(&writeReady);
    pthread_mutex_unlock(&writeGate);
    if (started)
        pthread_join(writer, NULL);
    CHECK(!sd()->close_r(&reent, &file), "watched file closes");
    putTotals();
    CHECK(wiiu_files_seal_storage_totals(wiiu_files_storage_generation()), "totals seal before rename");
    CHECK(!sd()->rename_r(&reent, at("watch/database"), at("watch/renamed")) && sizeOf("watch/storage-totals.txt") == -1,
        "a rename invalidates totals");
    putTotals();
    CHECK(wiiu_files_seal_storage_totals(wiiu_files_storage_generation()), "totals seal before unlink");
    CHECK(!sd()->unlink_r(&reent, at("watch/renamed")) && sizeOf("watch/storage-totals.txt") == -1,
        "an unlink invalidates totals");
    putTotals();
    generation = wiiu_files_storage_generation();
    CHECK(wiiu_files_seal_storage_totals(generation), "totals seal before an unrelated write");
    CHECK(!openOn(&file, "unrelated", O_RDWR | O_CREAT | O_TRUNC), "unrelated file opens");
    CHECK(sd()->write_r(&reent, &file, "log", 3) == 3, "unrelated write works");
    CHECK(!sd()->close_r(&reent, &file) && sizeOf("watch/storage-totals.txt") == 6, "unrelated writes keep totals");
    CHECK(!openOn(&file, "watch/storage-totals.txt.new", O_RDWR | O_CREAT | O_TRUNC), "new totals open");
    CHECK(sd()->write_r(&reent, &file, "totals", 6) == 6 && !sd()->close_r(&reent, &file), "new totals write");
    CHECK(!sd()->rename_r(&reent, at("watch/storage-totals.txt.new"), at("watch/storage-totals.txt"))
        && wiiu_files_storage_generation() == generation, "saving totals does not invalidate them");
    CHECK(!openOn(&file, "watch/database", O_RDWR | O_CREAT), "database reopens");
    CHECK(!sd()->close_r(&reent, &file), "database closes again");
    struct FakeFile many[STORAGE_FILES + 1];
    for (unsigned i = 0; i < STORAGE_FILES + 1; ++i)
        CHECK(!openOn(&many[i], "watch/database", O_RDWR), "many writable handles open");
    putTotals();
    CHECK(!wiiu_files_seal_storage_totals(wiiu_files_storage_generation()) && sizeOf("watch/storage-totals.txt") == -1,
        "a full handle table disables saved totals");
    for (unsigned i = 0; i < STORAGE_FILES + 1; ++i)
        CHECK(!sd()->close_r(&reent, &many[i]), "many writable handles close");
}

static off_t tell(struct FakeFile* file)
{
    return sd()->seek_r(&reent, file, 0, SEEK_CUR);
}

// Whether bytes [from, to) of the file on disk are all zero.
static int zerosIn(const char* name, long from, long to)
{
    FILE* file = fopen(at(name), "rb");
    if (!file || fseek(file, from, SEEK_SET)) {
        if (file)
            fclose(file);
        return 0;
    }
    int zeros = 1;
    for (long i = from; i < to && zeros; ++i)
        zeros = fgetc(file) == 0;
    fclose(file);
    return zeros;
}

static void wutRefusesTest(void)
{
    struct FakeFile file;
    CHECK(!fakeWut.open_r(&reent, &file, at("wut.bin"), O_RDWR | O_CREAT | O_TRUNC, 0644), "open");
    CHECK(fakeWut.write_r(&reent, &file, "abcd", 4) == 4, "write");
    reent._errno = 0;
    CHECK(fakeWut.seek_r(&reent, &file, 10, SEEK_SET) < 0 && reent._errno == EINVAL, "the fake refuses a seek past the end");
    reent._errno = 0;
    CHECK(fakeWut.ftruncate_r(&reent, &file, 10) < 0 && reent._errno == EINVAL, "the fake refuses a growing ftruncate");
    fakeWut.close_r(&reent, &file);
}

static void seekPastEndTest(void)
{
    struct FakeFile file;
    char got[8];
    CHECK(!openOn(&file, "seek.bin", O_RDWR | O_CREAT | O_TRUNC), "open");
    CHECK(sd()->write_r(&reent, &file, "abcd", 4) == 4, "write");
    CHECK(sd()->seek_r(&reent, &file, 100, SEEK_SET) == 100, "a seek past the end answers its position");
    CHECK(strstr(logged, "files: a seek past a file's end parks it there, a write fills the gap with zeros\n"),
        "the first one is logged: %s", logged);
    CHECK(sizeOf("seek.bin") == 4, "the seek leaves the file at 4 bytes, %ld", sizeOf("seek.bin"));
    CHECK(tell(&file) == 100, "SEEK_CUR from there");
    CHECK(sd()->read_r(&reent, &file, got, sizeof(got)) == 0, "a read there gets nothing");
    CHECK(sd()->seek_r(&reent, &file, 20, SEEK_CUR) == 120, "SEEK_CUR past the end again");
    CHECK(sd()->write_r(&reent, &file, "xy", 2) == 2, "a write there");
    CHECK(sizeOf("seek.bin") == 122, "the write grows the file to 122, %ld", sizeOf("seek.bin"));
    CHECK(zerosIn("seek.bin", 4, 120), "the gap is zeros");
    CHECK(tell(&file) == 122, "the position follows the write");
    CHECK(sd()->seek_r(&reent, &file, 10, SEEK_END) == 132, "SEEK_END past the end");
    CHECK(sd()->seek_r(&reent, &file, 2, SEEK_SET) == 2, "a seek back inside");
    CHECK(sd()->read_r(&reent, &file, got, 2) == 2 && !memcmp(got, "cd", 2), "reads from there");
    CHECK(sd()->seek_r(&reent, &file, -1, SEEK_SET) < 0 && reent._errno == EINVAL, "a negative seek still fails");
    CHECK(tell(&file) == 4, "and leaves the position");
    sd()->close_r(&reent, &file);
}

static void truncateTest(void)
{
    struct FakeFile file;
    char got[4];
    CHECK(!openOn(&file, "truncate.bin", O_RDWR | O_CREAT | O_TRUNC), "open");
    CHECK(sd()->write_r(&reent, &file, "abcd", 4) == 4, "write");
    CHECK(sd()->seek_r(&reent, &file, 2, SEEK_SET) == 2, "seek");
    CHECK(!sd()->ftruncate_r(&reent, &file, 4096), "a growing ftruncate");
    CHECK(sizeOf("truncate.bin") == 4096 && zerosIn("truncate.bin", 4, 4096), "grows with zeros, %ld",
        sizeOf("truncate.bin"));
    CHECK(tell(&file) == 2, "and keeps the position");
    CHECK(sd()->read_r(&reent, &file, got, 2) == 2 && !memcmp(got, "cd", 2), "reads from it");

    // wut leaves FSA at the new length here, and its own offset at 50.
    CHECK(sd()->seek_r(&reent, &file, 50, SEEK_SET) == 50, "seek to 50");
    CHECK(!sd()->ftruncate_r(&reent, &file, 80), "a shrinking ftruncate");
    CHECK(tell(&file) == 50, "keeps the position inside");
    CHECK(sd()->write_r(&reent, &file, "Q", 1) == 1, "write at 50");
    CHECK(sizeOf("truncate.bin") == 80, "the write lands inside, %ld", sizeOf("truncate.bin"));

    CHECK(sd()->seek_r(&reent, &file, 3000, SEEK_SET) == 3000, "a seek past the end");
    CHECK(!sd()->ftruncate_r(&reent, &file, 1000), "growing with the file parked");
    CHECK(tell(&file) == 3000, "keeps the parked position");
    CHECK(sd()->write_r(&reent, &file, "z", 1) == 1, "a write there");
    CHECK(sizeOf("truncate.bin") == 3001 && zerosIn("truncate.bin", 80, 3000), "fills from the end, %ld",
        sizeOf("truncate.bin"));
    CHECK(!sd()->ftruncate_r(&reent, &file, 10), "a shrinking ftruncate below the position");
    CHECK(tell(&file) == 3001, "parks the position past the new end");
    CHECK(sizeOf("truncate.bin") == 10, "and leaves the file at 10, %ld", sizeOf("truncate.bin"));
    sd()->close_r(&reent, &file);
}

static void tableFullTest(void)
{
    struct FakeFile files[PARKED_MAX + 1];
    char name[32];
    for (int i = 0; i <= PARKED_MAX; ++i) {
        snprintf(name, sizeof(name), "full%d.bin", i);
        CHECK(!openOn(&files[i], name, O_RDWR | O_CREAT | O_TRUNC), "open %d", i);
    }
    for (int i = 0; i < PARKED_MAX; ++i)
        CHECK(sd()->seek_r(&reent, &files[i], 10, SEEK_SET) == 10, "park %d", i);
    reent._errno = 0;
    CHECK(sd()->seek_r(&reent, &files[PARKED_MAX], 10, SEEK_SET) < 0 && reent._errno == EINVAL,
        "with the table full a seek past the end fails");
    CHECK(strstr(logged, "files: 32 files are past their end, a seek past the end of another fails\n"),
        "and that's logged once: %s", logged);
    sd()->close_r(&reent, &files[0]);
    CHECK(sd()->seek_r(&reent, &files[PARKED_MAX], 10, SEEK_SET) == 10, "a close frees a place");
    for (int i = 1; i <= PARKED_MAX; ++i)
        sd()->close_r(&reent, &files[i]);
}

// The file files_fsync stands for, since the fake device has no descriptor table.
static struct FakeFile* syncedFile;

static int files_fsync(int fd)
{
    (void)fd;
    return sd()->fsync_r(&reent, syncedFile);
}

static int otherThreadNoWait = -1;

static void* askNoWait(void* unused)
{
    (void)unused;
    otherThreadNoWait = noWaitCheck();
    return NULL;
}

// A thread that defers its syncs leaves fsync to the writer, and wiiu_files_fsync_here syncs at once.
// Runs last, since the thread defers from then on.
static void syncHereTest(void)
{
    struct FakeFile file;
    CHECK(!openOn(&file, "synced", O_RDWR | O_CREAT | O_TRUNC), "open failed");
    wiiu_files_defer_syncs();
    CHECK(noWaitCheck && noWaitCheck(), "a thread that defers can wait on the writer");
    pthread_t other;
    pthread_create(&other, NULL, askNoWait, NULL);
    pthread_join(other, NULL);
    CHECK(otherThreadNoWait == 0, "a thread that doesn't defer never waits on the writer");
    holdWriterCalls = 1;
    int syncs = fakeSyncs, calls = writerCalls;
    CHECK(!sd()->fsync_r(&reent, &file), "a deferred sync failed");
    CHECK(fakeSyncs == syncs && writerCalls == calls + 1, "a deferred sync ran at once");
    syncedFile = &file;
    syncs = fakeSyncs;
    calls = writerCalls;
    CHECK(!wiiu_files_fsync_here(file.fd), "a sync here failed");
    CHECK(fakeSyncs == syncs + 1 && writerCalls == calls, "a sync here was left to the writer");
    syncs = fakeSyncs;
    CHECK(!sd()->fsync_r(&reent, &file), "the next deferred sync failed");
    CHECK(fakeSyncs == syncs, "the thread stopped deferring after a sync here");
    holdWriterCalls = 0;
    heldWork(NULL);
    CHECK(fakeSyncs == syncs + 1, "the writer didn't sync the deferred file");
    sd()->close_r(&reent, &file);
    printf("sync here: at once from a thread that defers, which still defers after\n");
}

static void alignedTest(void)
{
    struct FakeFile file;
    static char page[4096 + 1];
    memset(page, 'p', sizeof(page));
    CHECK(!openOn(&file, "aligned.bin", O_RDWR | O_CREAT | O_TRUNC), "open");
    int before = writeCalls;
    // One past a 64-byte boundary, which wut would split in three.
    CHECK(sd()->write_r(&reent, &file, page + 1, 4096) == 4096, "write a page");
    CHECK(writeCalls - before == 1, "a page from an unaligned buffer is one call, %d", writeCalls - before);
    sd()->close_r(&reent, &file);
}

static void offTest(void)
{
    struct FakeFile file;
    CHECK(!openOn(&file, "off.bin", O_RDWR | O_CREAT | O_TRUNC), "open");
    CHECK(sd()->write_r(&reent, &file, "abcd", 4) == 4, "write");
    reent._errno = 0;
    CHECK(sd()->seek_r(&reent, &file, 100, SEEK_SET) < 0 && reent._errno == EINVAL, "a seek past the end fails");
    CHECK(strstr(logged, "files: a seek past a file's end fails, WEBKIT_INDEXEDDB_EXTEND=0\n"), "logged: %s", logged);
    reent._errno = 0;
    CHECK(sd()->ftruncate_r(&reent, &file, 100) < 0 && reent._errno == EINVAL, "a growing ftruncate fails");
    CHECK(sizeOf("off.bin") == 4, "the file stays at 4, %ld", sizeOf("off.bin"));
    CHECK(tell(&file) == 4, "and so does the position");
    sd()->close_r(&reent, &file);
}

// SQLite's file on the device, through the calls the unix VFS makes.
struct VfsFile {
    sqlite3_file base;
    struct FakeFile file;
    char path[512];
    int deleteOnClose;
};

static int vfsClose(sqlite3_file* base)
{
    struct VfsFile* file = (struct VfsFile*)base;
    int result = sd()->close_r(&reent, &file->file) ? SQLITE_IOERR_CLOSE : SQLITE_OK;
    if (file->deleteOnClose)
        sd()->unlink_r(&reent, file->path);
    return result;
}

static int vfsRead(sqlite3_file* base, void* buffer, int amount, sqlite3_int64 offset)
{
    struct VfsFile* file = (struct VfsFile*)base;
    if (sd()->seek_r(&reent, &file->file, offset, SEEK_SET) != offset)
        return SQLITE_IOERR_READ;
    int got = 0;
    while (got < amount) {
        ssize_t n = sd()->read_r(&reent, &file->file, (char*)buffer + got, amount - got);
        if (n < 0)
            return SQLITE_IOERR_READ;
        if (!n)
            break;
        got += n;
    }
    if (got == amount)
        return SQLITE_OK;
    memset((char*)buffer + got, 0, amount - got);
    return SQLITE_IOERR_SHORT_READ;
}

static int vfsWrite(sqlite3_file* base, const void* buffer, int amount, sqlite3_int64 offset)
{
    struct VfsFile* file = (struct VfsFile*)base;
    if (sd()->seek_r(&reent, &file->file, offset, SEEK_SET) != offset)
        return SQLITE_IOERR_WRITE;
    int wrote = 0;
    while (wrote < amount) {
        ssize_t n = sd()->write_r(&reent, &file->file, (const char*)buffer + wrote, amount - wrote);
        if (n <= 0)
            return SQLITE_IOERR_WRITE;
        wrote += n;
    }
    return SQLITE_OK;
}

static int vfsTruncate(sqlite3_file* base, sqlite3_int64 size)
{
    struct VfsFile* file = (struct VfsFile*)base;
    return sd()->ftruncate_r(&reent, &file->file, size) ? SQLITE_IOERR_TRUNCATE : SQLITE_OK;
}

static int vfsSync(sqlite3_file* base, int flags)
{
    (void)flags;
    struct VfsFile* file = (struct VfsFile*)base;
    return sd()->fsync_r(&reent, &file->file) ? SQLITE_IOERR_FSYNC : SQLITE_OK;
}

static int vfsFileSize(sqlite3_file* base, sqlite3_int64* size)
{
    struct VfsFile* file = (struct VfsFile*)base;
    struct stat info;
    if (sd()->fstat_r(&reent, &file->file, &info))
        return SQLITE_IOERR_FSTAT;
    *size = info.st_size;
    return SQLITE_OK;
}

static int vfsLock(sqlite3_file* base, int level)
{
    (void)base, (void)level;
    return SQLITE_OK;
}

static int vfsCheckReservedLock(sqlite3_file* base, int* reserved)
{
    (void)base;
    *reserved = 0;
    return SQLITE_OK;
}

static int vfsFileControl(sqlite3_file* base, int op, void* argument)
{
    (void)base, (void)op, (void)argument;
    return SQLITE_NOTFOUND;
}

static int vfsSectorSize(sqlite3_file* base)
{
    (void)base;
    return 512;
}

static int vfsDeviceCharacteristics(sqlite3_file* base)
{
    (void)base;
    return 0;
}

static const sqlite3_io_methods vfsMethods = {
    .iVersion = 1,
    .xClose = vfsClose,
    .xRead = vfsRead,
    .xWrite = vfsWrite,
    .xTruncate = vfsTruncate,
    .xSync = vfsSync,
    .xFileSize = vfsFileSize,
    .xLock = vfsLock,
    .xUnlock = vfsLock,
    .xCheckReservedLock = vfsCheckReservedLock,
    .xFileControl = vfsFileControl,
    .xSectorSize = vfsSectorSize,
    .xDeviceCharacteristics = vfsDeviceCharacteristics,
};

static int vfsOpen(sqlite3_vfs* vfs, const char* name, sqlite3_file* base, int flags, int* outFlags)
{
    (void)vfs;
    static int temporary;
    struct VfsFile* file = (struct VfsFile*)base;
    memset(file, 0, sizeof(*file));
    if (name)
        snprintf(file->path, sizeof(file->path), "%s", name);
    else
        snprintf(file->path, sizeof(file->path), "%s/temp%d", folder, ++temporary);
    int mode = flags & SQLITE_OPEN_READWRITE ? O_RDWR : O_RDONLY;
    if (flags & SQLITE_OPEN_CREATE)
        mode |= O_CREAT;
    if (flags & SQLITE_OPEN_EXCLUSIVE)
        mode |= O_EXCL;
    if (sd()->open_r(&reent, &file->file, file->path, mode, 0644))
        return SQLITE_CANTOPEN;
    file->deleteOnClose = !name || (flags & SQLITE_OPEN_DELETEONCLOSE);
    if (outFlags)
        *outFlags = flags;
    file->base.pMethods = &vfsMethods;
    return SQLITE_OK;
}

static int vfsDelete(sqlite3_vfs* vfs, const char* name, int sync)
{
    (void)vfs, (void)sync;
    if (!sd()->unlink_r(&reent, name))
        return SQLITE_OK;
    return reent._errno == ENOENT ? SQLITE_IOERR_DELETE_NOENT : SQLITE_IOERR_DELETE;
}

static int vfsAccess(sqlite3_vfs* vfs, const char* name, int flags, int* result)
{
    (void)vfs;
    struct stat info;
    int found = !sd()->stat_r(&reent, name, &info);
    // The unix VFS counts an empty file as not there, so an emptied journal isn't hot.
    *result = flags == SQLITE_ACCESS_EXISTS ? found && (!S_ISREG(info.st_mode) || info.st_size > 0) : found;
    return SQLITE_OK;
}

static int vfsFullPathname(sqlite3_vfs* vfs, const char* name, int size, char* out)
{
    (void)vfs;
    snprintf(out, size, "%s", name);
    return SQLITE_OK;
}

static int vfsRandomness(sqlite3_vfs* vfs, int size, char* out)
{
    (void)vfs;
    return sqlite3_vfs_find(NULL)->xRandomness(sqlite3_vfs_find(NULL), size, out);
}

static int vfsSleep(sqlite3_vfs* vfs, int microseconds)
{
    (void)vfs;
    return sqlite3_vfs_find(NULL)->xSleep(sqlite3_vfs_find(NULL), microseconds);
}

static int vfsCurrentTime(sqlite3_vfs* vfs, double* now)
{
    (void)vfs;
    return sqlite3_vfs_find(NULL)->xCurrentTime(sqlite3_vfs_find(NULL), now);
}

static int vfsGetLastError(sqlite3_vfs* vfs, int size, char* out)
{
    (void)vfs, (void)size, (void)out;
    return reent._errno;
}

static sqlite3_vfs vfs = {
    .iVersion = 1,
    .szOsFile = sizeof(struct VfsFile),
    .mxPathname = 512,
    .zName = "wiiu-sd",
    .xOpen = vfsOpen,
    .xDelete = vfsDelete,
    .xAccess = vfsAccess,
    .xFullPathname = vfsFullPathname,
    .xRandomness = vfsRandomness,
    .xSleep = vfsSleep,
    .xCurrentTime = vfsCurrentTime,
    .xGetLastError = vfsGetLastError,
};

// Runs sql, and on a failure says which step it was with SQLite's extended code, the way
// browsertest's sqlite check does on the console.
static int run(sqlite3* db, const char* step, const char* sql)
{
    char* message = NULL;
    int result = sqlite3_exec(db, sql, NULL, NULL, &message);
    if (result != SQLITE_OK) {
        fprintf(stderr, "  %s: %s (%d)\n", step, message ? message : "?", sqlite3_extended_errcode(db));
        sqlite3_free(message);
    }
    return result == SQLITE_OK ? 0 : sqlite3_extended_errcode(db);
}

static sqlite3_int64 single(sqlite3* db, const char* sql)
{
    sqlite3_stmt* statement;
    sqlite3_int64 value = -1;
    if (sqlite3_prepare_v2(db, sql, -1, &statement, NULL) == SQLITE_OK && sqlite3_step(statement) == SQLITE_ROW)
        value = sqlite3_column_int64(statement, 0);
    sqlite3_finalize(statement);
    return value;
}

static int journalMode(sqlite3* db, const char* mode)
{
    char sql[64];
    snprintf(sql, sizeof(sql), "PRAGMA journal_mode=%s", mode);
    sqlite3_stmt* statement;
    int matches = 0;
    if (sqlite3_prepare_v2(db, sql, -1, &statement, NULL) == SQLITE_OK && sqlite3_step(statement) == SQLITE_ROW)
        matches = !sqlite3_stricmp((const char*)sqlite3_column_text(statement, 0), mode);
    sqlite3_finalize(statement);
    return matches;
}

static sqlite3* openDatabase(const char* path)
{
    sqlite3* db = NULL;
    if (sqlite3_open_v2(path, &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, "wiiu-sd") != SQLITE_OK) {
        fprintf(stderr, "  open: %s\n", db ? sqlite3_errmsg(db) : "no memory");
        sqlite3_close(db);
        return NULL;
    }
    return db;
}

// 300 rows of 700 bytes, most of them changed and some deleted in a second transaction, a few
// hundred KiB over 4 KiB pages with a cache of 8, so pages spill to the file mid-transaction.
static void databaseTest(const char* mode, const char* synchronous)
{
    char name[64], journal[80], setup[160];
    snprintf(name, sizeof(name), "%s-%s.db", mode, synchronous);
    snprintf(journal, sizeof(journal), "%s-journal", name);
    const char* path = at(name);
    unlink(path);
    unlink(at(journal));
    snprintf(setup, sizeof(setup), "PRAGMA temp_store=MEMORY; PRAGMA synchronous=%s; PRAGMA cache_size=8", synchronous);
    int before = refusedSeeks;
    sqlite3* db = openDatabase(path);
    CHECK(db, "%s: opens", name);
    if (!db)
        return;
    CHECK(!run(db, "setup", setup), "%s: setup", name);
    CHECK(journalMode(db, mode), "%s: journal_mode=%s", name, mode);
    CHECK(!run(db, "create", "CREATE TABLE t(id INTEGER PRIMARY KEY, body TEXT)"), "%s: creates a table", name);
    CHECK(refusedSeeks > before, "%s: SQLite seeks past the end of the new file", name);
    CHECK(!run(db, "insert",
              "BEGIN; WITH RECURSIVE n(i) AS (SELECT 1 UNION ALL SELECT i + 1 FROM n WHERE i < 300) "
              "INSERT INTO t(id, body) SELECT i, printf('%0700d', i) FROM n; COMMIT"),
        "%s: adds 300 rows", name);
    CHECK(!run(db, "change",
              "BEGIN; UPDATE t SET body = printf('%0650d', id * 7) WHERE id % 3 != 0; DELETE FROM t WHERE id % 10 = 0; "
              "COMMIT"),
        "%s: changes and deletes", name);
    sqlite3_close(db);

    if (!strcmp(mode, "DELETE"))
        CHECK(sizeOf(journal) < 0, "%s: the journal is gone", name);
    else if (!strcmp(mode, "TRUNCATE"))
        CHECK(sizeOf(journal) == 0, "%s: the journal is cut to 0, %ld", name, sizeOf(journal));
    else if (!strcmp(mode, "PERSIST"))
        CHECK(sizeOf(journal) > 0, "%s: the journal stays", name);

    db = openDatabase(path);
    CHECK(db, "%s: opens again", name);
    if (!db)
        return;
    sqlite3_stmt* statement;
    const char* check = NULL;
    if (sqlite3_prepare_v2(db, "PRAGMA integrity_check", -1, &statement, NULL) == SQLITE_OK
        && sqlite3_step(statement) == SQLITE_ROW)
        check = (const char*)sqlite3_column_text(statement, 0);
    CHECK(check && !strcmp(check, "ok"), "%s: integrity_check says %s", name, check ? check : "nothing");
    sqlite3_finalize(statement);
    CHECK(single(db, "SELECT count(*) FROM t") == 270, "%s: 270 rows", name);
    // 180 changed rows of 650 and 90 left at 700.
    CHECK(single(db, "SELECT sum(length(body)) FROM t") == 180 * 650 + 90 * 700, "%s: the bodies add up", name);
    CHECK(single(db, "SELECT count(*) FROM t WHERE id % 3 = 0 AND body = printf('%0700d', id)") == 90,
        "%s: unchanged rows read back", name);
    sqlite3_close(db);
}

// A page written to a new file at 3 pages in: the file grows to 4 pages, 3 of them zeros.
static void pagePastEndTest(void)
{
    sqlite3_file* file = malloc(vfs.szOsFile);
    const char* path = at("page.db");
    unlink(path);
    int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_MAIN_DB;
    CHECK(vfs.xOpen(&vfs, path, file, flags, NULL) == SQLITE_OK, "open");
    static char page[4096], back[4096];
    memset(page, 'P', sizeof(page));
    widestGap = 0;
    CHECK(file->pMethods->xWrite(file, page, sizeof(page), 3 * 4096) == SQLITE_OK, "a page write past the end");
    CHECK(widestGap == 3 * 4096, "wut got a seek 3 pages past the end, %ld", (long)widestGap);
    sqlite3_int64 size = 0;
    CHECK(file->pMethods->xFileSize(file, &size) == SQLITE_OK && size == 4 * 4096, "the file is 4 pages, %lld", size);
    CHECK(zerosIn("page.db", 0, 3 * 4096), "the 3 before it are zeros");
    CHECK(file->pMethods->xRead(file, back, sizeof(back), 3 * 4096) == SQLITE_OK && !memcmp(back, page, sizeof(page)),
        "it reads back");
    CHECK(file->pMethods->xRead(file, back, 16, 5 * 4096) == SQLITE_IOERR_SHORT_READ, "a read past the end is short");
    file->pMethods->xClose(file);
    free(file);
}

static void databaseOffTest(void)
{
    const char* path = at("off.db");
    unlink(path);
    sqlite3* db = openDatabase(path);
    CHECK(db, "opens");
    if (!db)
        return;
    run(db, "setup", "PRAGMA temp_store=MEMORY; PRAGMA journal_mode=TRUNCATE");
    int result = run(db, "create", "CREATE TABLE t(id INTEGER PRIMARY KEY)");
    CHECK(result == SQLITE_IOERR_READ, "creating a table fails with 266, %d", result);
    sqlite3_close(db);
}

int main(int argc, char** argv)
{
    int off = argc > 1 && !strcmp(argv[1], "off");
    snprintf(folder, sizeof(folder), "%s/files-test-XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    if (!mkdtemp(folder)) {
        perror("mkdtemp");
        return 1;
    }
    if (sd() == &fakeWut) {
        fprintf(stderr, "files-test: files.c didn't wrap the device\n");
        return 1;
    }
    sqlite3_vfs_register(&vfs, 0);
    wutRefusesTest();
    if (off) {
        offTest();
        databaseOffTest();
    } else {
        seekPastEndTest();
        truncateTest();
        tableFullTest();
        alignedTest();
        pagePastEndTest();
        const char* modes[] = { "DELETE", "TRUNCATE", "PERSIST", "MEMORY" };
        for (size_t i = 0; i < sizeof(modes) / sizeof(modes[0]); ++i) {
            databaseTest(modes[i], "FULL");
            databaseTest(modes[i], "OFF");
        }
        syncHereTest();
        char path[1024];
        snprintf(path, sizeof(path), "fs:%s", folder);
        int stop = 0;
        CHECK(!wiiu_files_list(path, listed, &stop) && listedEntries > 1, "listing completes");
        listedEntries = 0;
        stop = 7;
        CHECK(wiiu_files_list(path, listed, &stop) == 7 && listedEntries == 1, "listing stops at the callback");
        CHECK(wiiu_files_list("unknown:", listed, &stop) == -1 && errno == ENODEV, "listing rejects an unknown device");
        storageTotalsTest();
    }
    char command[600];
    snprintf(command, sizeof(command), "rm -rf '%s'", folder);
    if (system(command))
        fprintf(stderr, "couldn't remove %s\n", folder);
    if (failures) {
        fprintf(stderr, "files-test%s: %d failed\n", off ? " off" : "", failures);
        return 1;
    }
    printf("files-test%s: ok\n", off ? " off" : "");
    return 0;
}
