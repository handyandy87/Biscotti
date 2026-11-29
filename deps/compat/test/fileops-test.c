/*
 * fileops.c on the Mac, over a fake of wut's file device that refuses what wut refuses: open's flag
 * mixes with no FSA mode, rename onto a taken name, and statvfs on the SD card. Its files are real
 * ones in a temporary folder. FSA's free space and device info calls answer from the test.
 */

#include <coreinit/filesystem_fsa.h>
#include <errno.h>
#include <fcntl.h>
#include <reent.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/iosupport.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

int wiiu_fileops_open(const devoptab_t* wut, struct _reent* r, void* file, const char* path, int flags, int mode);
int wiiu_fileops_rename(const devoptab_t* wut, struct _reent* r, const char* from, const char* to);
int wiiu_fileops_statvfs(const devoptab_t* wut, struct _reent* r, const char* path, struct statvfs* buffer);

// fileops.c's copy of wut's device data.
struct WutDevice {
    devoptab_t device;
    bool setup;
    bool mounted;
    bool isSDCard;
    char name[32];
    char mountPath[0x80];
    char cwd[FS_MAX_PATH + 1];
    FSAClientHandle clientHandle;
    uint64_t deviceSizeInSectors;
    uint32_t deviceSectorSize;
};

static int failures;

#define CHECK(condition, ...)                          \
    do {                                               \
        if (!(condition)) {                            \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
            fprintf(stderr, __VA_ARGS__);              \
            fputc('\n', stderr);                       \
            ++failures;                                \
        }                                              \
    } while (0)

static int opens, stats;
// The next rename onto this name fails once, or twice with failRenameAgain set.
static const char* failRenameTo;
static int failRenameAgain;

static int fail(struct _reent* r)
{
    r->_errno = errno;
    return -1;
}

// wut's open: the same table of flag mixes, each onto the fopen mode FSA would get.
static int fakeOpen(struct _reent* r, void* file, const char* path, int flags, int mode)
{
    ++opens;
    int access = flags & O_ACCMODE, common = flags & (O_CREAT | O_TRUNC | O_APPEND), excl = flags & O_EXCL;
    int real;
    bool createIfMissing = false, failIfMissing = false;
    if (access == O_RDONLY && !common)
        real = O_RDONLY;
    else if (access == O_RDWR && !common)
        real = O_RDWR;
    else if (access == O_WRONLY && common == (O_CREAT | O_TRUNC))
        real = O_WRONLY | O_CREAT | O_TRUNC;
    else if (access == O_RDWR && common == (O_CREAT | O_TRUNC))
        real = O_RDWR | O_CREAT | O_TRUNC;
    else if (access == O_WRONLY && common == O_CREAT && excl)
        real = O_WRONLY | O_CREAT | O_TRUNC;
    else if (access == O_RDWR && common == O_CREAT && excl)
        real = O_RDWR | O_CREAT | O_TRUNC;
    else if (access == O_WRONLY && common == (O_CREAT | O_APPEND))
        real = O_WRONLY | O_CREAT | O_APPEND;
    else if (access == O_RDWR && common == (O_CREAT | O_APPEND))
        real = O_RDWR | O_CREAT | O_APPEND;
    else if (access == O_WRONLY && common == O_CREAT) {
        createIfMissing = true;
        real = O_WRONLY;
    } else if (access == O_RDWR && common == O_CREAT) {
        createIfMissing = true;
        real = O_RDWR;
    } else if (access == O_WRONLY && common == O_APPEND) {
        failIfMissing = true;
        real = O_WRONLY | O_CREAT | O_APPEND;
    } else if (access == O_WRONLY && common == O_TRUNC) {
        failIfMissing = true;
        real = O_WRONLY | O_CREAT | O_TRUNC;
    } else {
        r->_errno = EINVAL;
        return -1;
    }
    if (createIfMissing || failIfMissing || (flags & (O_EXCL | O_CREAT)) == (O_EXCL | O_CREAT)) {
        struct stat info;
        if (stat(path, &info)) {
            if (createIfMissing)
                real |= O_CREAT;
            else if (failIfMissing)
                return fail(r);
        } else if ((flags & (O_EXCL | O_CREAT)) == (O_EXCL | O_CREAT)) {
            r->_errno = EEXIST;
            return -1;
        }
    }
    int fd = open(path, real, mode);
    if (fd < 0)
        return fail(r);
    *(int*)file = fd;
    return 0;
}

static int fakeClose(struct _reent* r, void* file)
{
    return close(*(int*)file) ? fail(r) : 0;
}

static int fakeStat(struct _reent* r, const char* path, struct stat* info)
{
    ++stats;
    return stat(path, info) ? fail(r) : 0;
}

static int fakeUnlink(struct _reent* r, const char* path)
{
    return unlink(path) ? fail(r) : 0;
}

static int fakeRmdir(struct _reent* r, const char* path)
{
    return rmdir(path) ? fail(r) : 0;
}

// FSA's rename: a taken name is EEXIST.
static int fakeRename(struct _reent* r, const char* from, const char* to)
{
    struct stat info;
    if (!stat(to, &info)) {
        r->_errno = EEXIST;
        return -1;
    }
    if (failRenameTo && !strcmp(to, failRenameTo)) {
        if (failRenameAgain)
            failRenameAgain = 0;
        else
            failRenameTo = NULL;
        r->_errno = EIO;
        return -1;
    }
    return rename(from, to) ? fail(r) : 0;
}

static int fakeStatvfs(struct _reent* r, const char* path, struct statvfs* buffer)
{
    (void)path;
    (void)buffer;
    r->_errno = ENOSYS;
    return -1;
}

static const devoptab_t wut = {
    .name = "fs",
    .structSize = sizeof(int),
    .open_r = fakeOpen,
    .close_r = fakeClose,
    .stat_r = fakeStat,
    .unlink_r = fakeUnlink,
    .rename_r = fakeRename,
    .statvfs_r = fakeStatvfs,
    .rmdir_r = fakeRmdir,
};

static char folder[256];

static const char* at(const char* name)
{
    static char paths[4][512];
    static int next;
    char* path = paths[next++ % 4];
    snprintf(path, 512, "%s/%s", folder, name);
    return path;
}

static void put(const char* name, const char* text)
{
    FILE* file = fopen(at(name), "wb");
    fputs(text, file);
    fclose(file);
}

static long sizeOf(const char* name)
{
    struct stat info;
    return stat(at(name), &info) ? -1 : (long)info.st_size;
}

static void got(const char* name, char* text, size_t size)
{
    text[0] = 0;
    FILE* file = fopen(at(name), "rb");
    if (!file)
        return;
    size_t length = fread(text, 1, size - 1, file);
    text[length] = 0;
    fclose(file);
}

static int openAs(const char* name, int flags, int* fd, int* error)
{
    struct _reent r = { 0, NULL };
    int result = wiiu_fileops_open(&wut, &r, fd, at(name), flags, 0666);
    *error = r._errno;
    return result;
}

static void opensTest(void)
{
    int fd, error;
    char text[64];

    put("a", "hello");
    CHECK(openAs("a", O_RDWR | O_TRUNC, &fd, &error) == 0, "O_RDWR|O_TRUNC on a file there: errno %d", error);
    if (!error) {
        CHECK(sizeOf("a") == 0, "truncated to %ld", sizeOf("a"));
        CHECK(write(fd, "xy", 2) == 2 && lseek(fd, 0, SEEK_SET) == 0 && read(fd, text, 2) == 2 && !memcmp(text, "xy", 2),
            "reads and writes");
        close(fd);
    }
    CHECK(openAs("missing", O_RDWR | O_TRUNC, &fd, &error) == -1 && error == ENOENT, "no O_CREAT on a missing file: errno %d", error);
    CHECK(sizeOf("missing") == -1, "nothing made");

    // newlib's truncate opens O_WRONLY on its own.
    put("b", "hello");
    CHECK(openAs("b", O_WRONLY, &fd, &error) == 0, "O_WRONLY: errno %d", error);
    if (!error) {
        CHECK(sizeOf("b") == 5, "O_WRONLY leaves the file as it was, size %ld", sizeOf("b"));
        CHECK(ftruncate(fd, 2) == 0, "ftruncate");
        close(fd);
        CHECK(sizeOf("b") == 2, "truncated to %ld", sizeOf("b"));
    }
    CHECK(openAs("missing", O_WRONLY, &fd, &error) == -1 && error == ENOENT, "O_WRONLY on a missing file: errno %d", error);

    CHECK(openAs("c", O_RDONLY | O_CREAT, &fd, &error) == 0, "O_RDONLY|O_CREAT: errno %d", error);
    if (!error) {
        CHECK(sizeOf("c") == 0, "made empty");
        CHECK(write(fd, "x", 1) == -1, "read only");
        close(fd);
    }

    put("d", "hello");
    CHECK(openAs("d", O_WRONLY | O_TRUNC | O_APPEND, &fd, &error) == 0, "O_WRONLY|O_TRUNC|O_APPEND: errno %d", error);
    if (!error) {
        CHECK(sizeOf("d") == 0, "truncated to %ld", sizeOf("d"));
        lseek(fd, 0, SEEK_SET);
        CHECK(write(fd, "ab", 2) == 2, "write");
        lseek(fd, 0, SEEK_SET);
        CHECK(write(fd, "cd", 2) == 2, "write");
        close(fd);
        got("d", text, sizeof(text));
        CHECK(!strcmp(text, "abcd"), "appends, got %s", text);
    }

    put("e", "hello");
    CHECK(openAs("e", O_RDWR | O_CREAT | O_EXCL | O_TRUNC, &fd, &error) == -1 && error == EEXIST, "O_EXCL on a file there: errno %d", error);
    CHECK(sizeOf("e") == 5, "left alone");
    CHECK(openAs("f", O_RDWR | O_CREAT | O_EXCL | O_TRUNC, &fd, &error) == 0, "O_EXCL on a missing file: errno %d", error);
    if (!error)
        close(fd);

    put("g", "hello");
    CHECK(openAs("g", O_RDWR | O_APPEND, &fd, &error) == 0, "O_RDWR|O_APPEND: errno %d", error);
    if (!error) {
        CHECK(write(fd, "!", 1) == 1, "write");
        close(fd);
        got("g", text, sizeof(text));
        CHECK(!strcmp(text, "hello!"), "appends, got %s", text);
    }

    mkdir(at("dir"), 0777);
    CHECK(openAs("dir", O_RDWR | O_TRUNC, &fd, &error) == -1 && error == EISDIR, "a folder: errno %d", error);

    // A mix wut has a mode for goes to it once and nothing else.
    opens = stats = 0;
    CHECK(openAs("h", O_RDWR | O_CREAT | O_TRUNC, &fd, &error) == 0, "O_RDWR|O_CREAT|O_TRUNC: errno %d", error);
    if (!error)
        close(fd);
    CHECK(opens == 1 && stats == 0, "straight to wut, %d opens %d stats", opens, stats);
}

static int renameAs(const char* from, const char* to, int* error)
{
    struct _reent r = { 0, NULL };
    int result = wiiu_fileops_rename(&wut, &r, at(from), at(to));
    *error = r._errno;
    return result;
}

static void renamesTest(void)
{
    int error;
    char text[64];

    put("new", "new");
    put("old", "old");
    CHECK(renameAs("new", "old", &error) == 0, "over a file: errno %d", error);
    got("old", text, sizeof(text));
    CHECK(!strcmp(text, "new"), "target has %s", text);
    CHECK(sizeOf("new") == -1 && sizeOf("old~old") == -1, "source and old target gone");

    CHECK(renameAs("old", "fresh", &error) == 0 && sizeOf("fresh") == 3, "onto a free name: errno %d", error);

    // A file already named like the backup is someone's and stays.
    put("new", "new");
    put("old", "old");
    put("old~old", "theirs");
    CHECK(renameAs("new", "old", &error) == 0, "with a file at the backup name: errno %d", error);
    got("old", text, sizeof(text));
    CHECK(!strcmp(text, "new"), "target has %s", text);
    got("old~old", text, sizeof(text));
    CHECK(!strcmp(text, "theirs") && sizeOf("old~old1") == -1, "file at the backup name has %s", text);
    unlink(at("old~old"));

    // The second step fails: the old target comes back.
    put("new", "new");
    put("old", "old");
    failRenameTo = at("old");
    CHECK(renameAs("new", "old", &error) == -1 && error == EIO, "second step fails: errno %d", error);
    failRenameTo = NULL;
    got("old", text, sizeof(text));
    CHECK(!strcmp(text, "old") && sizeOf("new") == 3 && sizeOf("old~old") == -1, "old target back, has %s", text);

    CHECK(renameAs("new", "new", &error) == 0 && sizeOf("new") == 3, "onto itself: errno %d", error);

    // Both steps fail: the old target stays at the backup name.
    put("new", "new");
    put("old", "old");
    failRenameTo = at("old");
    failRenameAgain = 1;
    CHECK(renameAs("new", "old", &error) == -1 && error == EIO, "both steps fail: errno %d", error);
    failRenameTo = NULL;
    failRenameAgain = 0;
    got("old~old", text, sizeof(text));
    CHECK(!strcmp(text, "old") && sizeOf("new") == 3 && sizeOf("old") == -1, "old target kept, backup has %s", text);
    unlink(at("old~old"));

    // A source named like the backup of a taken target takes the target's name.
    put("keep~old", "keep");
    put("keep", "old");
    CHECK(renameAs("keep~old", "keep", &error) == 0, "source under the backup name: errno %d", error);
    got("keep", text, sizeof(text));
    CHECK(sizeOf("keep~old") == -1 && sizeOf("keep~old1") == -1 && !strcmp(text, "keep"), "target has %s", text);

    // Every backup name taken: refused, nothing moved or removed.
    put("full", "full");
    put("into", "into");
    for (int n = 0; n < 100; ++n) {
        char name[32];
        snprintf(name, sizeof(name), n ? "into~old%d" : "into~old", n);
        put(name, "taken");
    }
    CHECK(renameAs("full", "into", &error) == -1 && error == EEXIST, "every backup name taken: errno %d", error);
    got("into", text, sizeof(text));
    CHECK(!strcmp(text, "into") && sizeOf("full") == 4 && sizeOf("into~old99") == 5 && sizeOf("into~old") == 5,
        "target has %s", text);
    for (int n = 0; n < 100; ++n) {
        char name[32];
        snprintf(name, sizeof(name), n ? "into~old%d" : "into~old", n);
        unlink(at(name));
    }

    mkdir(at("d1"), 0777);
    mkdir(at("d2"), 0777);
    put("d1/x", "x");
    CHECK(renameAs("d1", "d2", &error) == 0, "folder over an empty folder: errno %d", error);
    CHECK(sizeOf("d2/x") == 1 && sizeOf("d1") == -1, "moved");
    mkdir(at("d3"), 0777);
    CHECK(renameAs("d3", "d2", &error) == -1 && error == ENOTEMPTY, "over a folder with files: errno %d", error);
    CHECK(renameAs("new", "d3", &error) == -1 && error == EISDIR, "file over a folder: errno %d", error);
    CHECK(renameAs("d3", "new", &error) == -1 && error == ENOTDIR, "folder over a file: errno %d", error);
    CHECK(renameAs("nothing", "new", &error) == -1 && error == ENOENT, "missing source: errno %d", error);
}

static uint64_t freeSpace = 3ull << 30;
static FSError freeStatus = FS_ERROR_OK;
static char askedFree[2][FS_MAX_PATH + 1];
static int freeCalls;

FSError FSAGetFreeSpaceSize(FSAClientHandle client, const char* path, uint64_t* bytes)
{
    (void)client;
    snprintf(askedFree[freeCalls++ % 2], FS_MAX_PATH + 1, "%s", path);
    // FSA answers for a volume's root, not always for a folder under it.
    if (freeStatus != FS_ERROR_OK || strcmp(path, "/vol/external01"))
        return freeStatus != FS_ERROR_OK ? freeStatus : FS_ERROR_MEDIA_ERROR;
    *bytes = freeSpace;
    return FS_ERROR_OK;
}

FSError FSAGetDeviceInfo(FSAClientHandle client, const char* path, FSADeviceInfo* info)
{
    (void)client;
    if (strcmp(path, "/vol/external01"))
        return FS_ERROR_NOT_FOUND;
    info->deviceSizeInSectors = (64ull << 30) / 512;
    info->deviceSectorSize = 512;
    return FS_ERROR_OK;
}

static void statvfsTest(void)
{
    struct WutDevice device = { 0 };
    device.device = wut;
    snprintf(device.name, sizeof(device.name), "fs");
    device.device.name = device.name;
    device.isSDCard = true;
    snprintf(device.cwd, sizeof(device.cwd), "/vol/external01/wiiu/app");
    device.clientHandle = 7;
    struct _reent r = { 0, &device };
    struct statvfs info;

    freeCalls = 0;
    CHECK(wiiu_fileops_statvfs(&wut, &r, "fs:/vol/external01/wiiu/app/data", &info) == 0, "statvfs: errno %d", r._errno);
    CHECK(freeCalls == 2 && !strcmp(askedFree[0], "/vol/external01/wiiu/app/data") && !strcmp(askedFree[1], "/vol/external01"),
        "the folder, then the root: %s, %s", askedFree[0], askedFree[1]);
    CHECK(info.f_bsize == 512 && info.f_frsize == 512, "block size %lu", (unsigned long)info.f_bsize);
    CHECK((uint64_t)info.f_bavail * info.f_frsize == freeSpace && info.f_bfree == info.f_bavail, "free %llu",
        (unsigned long long)info.f_bavail * info.f_frsize);
    CHECK((uint64_t)info.f_blocks * info.f_frsize == 64ull << 30, "size %llu", (unsigned long long)info.f_blocks * info.f_frsize);

    freeCalls = 0;
    CHECK(wiiu_fileops_statvfs(&wut, &r, "data", &info) == 0 && !strcmp(askedFree[0], "/vol/external01/wiiu/app/data"),
        "relative path: %s", askedFree[0]);

    // A device bigger than fsblkcnt_t counts in sectors.
    freeSpace = 5ull << 40;
    CHECK(wiiu_fileops_statvfs(&wut, &r, "/vol/external01", &info) == 0, "big: errno %d", r._errno);
    CHECK((uint64_t)info.f_bavail * info.f_frsize == freeSpace && info.f_blocks >= info.f_bavail, "free %llu blocks %llu",
        (unsigned long long)info.f_bavail * info.f_frsize, (unsigned long long)info.f_blocks);
    freeSpace = 3ull << 30;

    freeStatus = FS_ERROR_MEDIA_ERROR;
    CHECK(wiiu_fileops_statvfs(&wut, &r, "/vol/external01", &info) == -1 && r._errno == EIO, "FSA fails: errno %d", r._errno);
    freeStatus = FS_ERROR_OK;

    // A layout fileops.c doesn't know keeps wut's answer.
    device.device.name = "fs";
    r._errno = 0;
    CHECK(wiiu_fileops_statvfs(&wut, &r, "/vol/external01", &info) == -1 && r._errno == ENOSYS, "unknown layout: errno %d", r._errno);
}

int main(void)
{
    snprintf(folder, sizeof(folder), "%s/fileops-test-XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    if (!mkdtemp(folder)) {
        perror("mkdtemp");
        return 1;
    }
    opensTest();
    renamesTest();
    statvfsTest();
    char command[600];
    snprintf(command, sizeof(command), "rm -rf '%s'", folder);
    if (system(command))
        fprintf(stderr, "couldn't remove %s\n", folder);
    if (failures) {
        fprintf(stderr, "fileops-test: %d failed\n", failures);
        return 1;
    }
    printf("fileops-test: ok\n");
    return 0;
}
