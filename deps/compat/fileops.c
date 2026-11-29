/*
 * The opens, renames and statvfs calls wut's file device refuses where POSIX has an answer.
 * files.c puts these in front of wut's device, and each one only steps in after wut says no.
 *
 * - open: wut maps the flags onto FSA's fopen modes and returns EINVAL for any mix that has no
 *   mode, like O_RDWR | O_TRUNC, O_WRONLY on its own (which newlib's truncate uses), O_RDONLY |
 *   O_CREAT, or O_TRUNC with O_APPEND. Here the file is checked for, and the call goes to wut
 *   again with O_CREAT added, which creates nothing once the file is there. A mix FSA has no mode
 *   for even then gets an empty file made first and is opened without O_TRUNC. O_EXCL is checked
 *   here too, so between the check and the open another thread can still make the file.
 * - rename: FSA won't rename onto a name that's taken. The old target moves to the first free
 *   one of <target>~old, <target>~old1 up to <target>~old99, the file takes its name, and the
 *   backup goes. FSA refusing a taken name is what claims the backup, so a file already there
 *   under one of those names is never touched. When the second rename fails the old target goes
 *   back, or stays at the backup name if that fails too. Between the two renames the target's name
 *   points at nothing, and power lost there leaves the old one at the backup name. A directory
 *   target has to be empty and is removed first.
 * - statvfs: wut answers ENOSYS on the SD card. Here FSA's free space call answers for the path,
 *   or for its volume's root when the path is a folder FSA won't answer for, and the device's size
 *   from FSA's device info.
 *
 * statvfs needs wut's FSA client, which wut keeps in its device data and doesn't export. The
 * layout below is wut 1.9.1's. A device whose name doesn't point into that layout gets ENOSYS
 * as before.
 */

#include <coreinit/filesystem_fsa.h>
#include <errno.h>
#include <fcntl.h>
#include <reent.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/iosupport.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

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

#ifdef __WIIU__
_Static_assert(offsetof(struct WutDevice, isSDCard) == 130, "wut 1.9.1's device layout");
_Static_assert(offsetof(struct WutDevice, clientHandle) == 932, "wut 1.9.1's device layout");
#endif

#define OLD_SUFFIX "~old"
#define OLD_NAMES 100

// An empty file at path, made or cut to 0.
static int emptyFile(const devoptab_t* wut, struct _reent* r, const char* path, int mode)
{
    void* scratch = calloc(1, wut->structSize);
    if (!scratch) {
        r->_errno = ENOMEM;
        return -1;
    }
    int result = wut->open_r(r, scratch, path, O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (result >= 0)
        wut->close_r(r, scratch);
    free(scratch);
    return result < 0 ? -1 : 0;
}

int wiiu_fileops_open(const devoptab_t* wut, struct _reent* r, void* file, const char* path, int flags, int mode)
{
    int savedErrno = r->_errno;
    int result = wut->open_r(r, file, path, flags, mode);
    if (result >= 0 || r->_errno != EINVAL || !path)
        return result;
    int access = flags & O_ACCMODE;
    if (access != O_RDONLY && access != O_WRONLY && access != O_RDWR)
        return -1;
    struct stat info;
    int exists = wut->stat_r(r, path, &info) == 0;
    if (!exists && r->_errno != ENOENT)
        return -1;
    if (exists && (flags & (O_CREAT | O_EXCL)) == (O_CREAT | O_EXCL)) {
        r->_errno = EEXIST;
        return -1;
    }
    if (!exists && !(flags & O_CREAT)) {
        r->_errno = ENOENT;
        return -1;
    }
    if (exists && S_ISDIR(info.st_mode)) {
        r->_errno = EISDIR;
        return -1;
    }
    r->_errno = savedErrno;
    int rest = flags & ~(O_ACCMODE | O_CREAT | O_EXCL | O_TRUNC | O_APPEND);
    // FSA has no read-only mode that creates or truncates, and none that truncates and appends.
    if (access == O_RDONLY || ((flags & O_TRUNC) && (flags & O_APPEND))) {
        if ((!exists || (flags & O_TRUNC)) && emptyFile(wut, r, path, mode) < 0)
            return -1;
        int then = access == O_RDONLY ? O_RDONLY : access | O_CREAT | O_APPEND;
        return wut->open_r(r, file, path, then | rest, mode);
    }
    return wut->open_r(r, file, path, (flags | O_CREAT) & ~O_EXCL, mode);
}

int wiiu_fileops_rename(const devoptab_t* wut, struct _reent* r, const char* from, const char* to)
{
    int savedErrno = r->_errno;
    if (wut->rename_r(r, from, to) == 0)
        return 0;
    if (r->_errno != EEXIST || !from || !to)
        return -1;
    struct stat source, target;
    if (wut->stat_r(r, from, &source) < 0)
        return -1;
    if (wut->stat_r(r, to, &target) < 0) {
        // Gone since: one more try.
        r->_errno = savedErrno;
        return wut->rename_r(r, from, to);
    }
    if (!strcmp(from, to)) {
        r->_errno = savedErrno;
        return 0;
    }
    if (S_ISDIR(source.st_mode) != S_ISDIR(target.st_mode)) {
        r->_errno = S_ISDIR(target.st_mode) ? EISDIR : ENOTDIR;
        return -1;
    }
    if (S_ISDIR(target.st_mode)) {
        if (!wut->rmdir_r) {
            r->_errno = EEXIST;
            return -1;
        }
        if (wut->rmdir_r(r, to) < 0) {
            if (r->_errno == EEXIST)
                r->_errno = ENOTEMPTY;
            return -1;
        }
        r->_errno = savedErrno;
        return wut->rename_r(r, from, to);
    }
    size_t length = strlen(to);
    // Room for the suffix and two digits.
    if (length + sizeof(OLD_SUFFIX) + 2 > FS_MAX_PATH) {
        r->_errno = ENAMETOOLONG;
        return -1;
    }
    char old[FS_MAX_PATH + 1];
    memcpy(old, to, length);
    memcpy(old + length, OLD_SUFFIX, sizeof(OLD_SUFFIX));
    int moved = -1;
    for (int n = 0; n < OLD_NAMES; ++n) {
        if (n)
            snprintf(old + length + sizeof(OLD_SUFFIX) - 1, 3, "%d", n);
        moved = wut->rename_r(r, to, old);
        if (moved == 0 || r->_errno != EEXIST)
            break;
    }
    if (moved < 0)
        return -1;
    if (wut->rename_r(r, from, to) < 0) {
        int error = r->_errno;
        wut->rename_r(r, old, to);
        r->_errno = error;
        return -1;
    }
    wut->unlink_r(r, old);
    r->_errno = savedErrno;
    return 0;
}

// The FSA path for path on device: what follows "name:", put after the device's working folder
// when it's relative. The volume root, /vol/<name>, goes in root.
static int fsaPath(const struct WutDevice* device, const char* path, char* full, char* root)
{
    const char* colon = strchr(path, ':');
    if (colon)
        path = colon + 1;
    int written;
    if (path[0] == '/')
        written = snprintf(full, FS_MAX_PATH + 1, "%s", path);
    else
        written = snprintf(full, FS_MAX_PATH + 1, "%s/%s", device->cwd, path);
    if (written < 0 || written > FS_MAX_PATH)
        return -1;
    const char* end = full;
    if (!strncmp(full, "/vol/", 5)) {
        end = strchr(full + 5, '/');
        if (!end)
            end = full + strlen(full);
    } else {
        end = strchr(full + 1, '/');
        if (!end)
            end = full + strlen(full);
    }
    memcpy(root, full, end - full);
    root[end - full] = 0;
    return 0;
}

int wiiu_fileops_statvfs(const devoptab_t* wut, struct _reent* r, const char* path, struct statvfs* buffer)
{
    int savedErrno = r->_errno;
    if (wut->statvfs_r) {
        if (wut->statvfs_r(r, path, buffer) == 0)
            return 0;
        if (r->_errno != ENOSYS)
            return -1;
    }
    const struct WutDevice* device = r->deviceData;
    if (!device || device->device.name != device->name || !path) {
        r->_errno = ENOSYS;
        return -1;
    }
    char full[FS_MAX_PATH + 1], root[FS_MAX_PATH + 1];
    if (fsaPath(device, path, full, root) < 0) {
        r->_errno = ENAMETOOLONG;
        return -1;
    }
    // Cemu's FSAGetFreeSpaceSize writes past the 8 bytes it's handed, over the caller's saved
    // registers, so the answer lands in a bigger buffer.
    uint64_t answer[32] = { 0 };
    FSError status = FSAGetFreeSpaceSize(device->clientHandle, full, answer);
    if (status != FS_ERROR_OK)
        status = FSAGetFreeSpaceSize(device->clientHandle, root, answer);
    uint64_t freeBytes = answer[0];
    if (status != FS_ERROR_OK) {
        r->_errno = status == FS_ERROR_NOT_FOUND ? ENOENT : EIO;
        return -1;
    }
    FSADeviceInfo info;
    uint64_t sectorSize = 512, total = freeBytes;
    if (FSAGetDeviceInfo(device->clientHandle, root, &info) == FS_ERROR_OK && info.deviceSectorSize) {
        sectorSize = info.deviceSectorSize;
        if (info.deviceSizeInSectors * sectorSize >= freeBytes)
            total = info.deviceSizeInSectors * sectorSize;
    }
    // Blocks of a sector each, or bigger when the count wouldn't fit fsblkcnt_t.
    uint64_t unit = sectorSize;
    while (total / unit > (uint64_t)(fsblkcnt_t)-1)
        unit <<= 1;
    memset(buffer, 0, sizeof(*buffer));
    buffer->f_bsize = unit;
    buffer->f_frsize = unit;
    buffer->f_blocks = total / unit;
    buffer->f_bfree = freeBytes / unit;
    buffer->f_bavail = freeBytes / unit;
    buffer->f_files = 0xFFFFFFFF;
    buffer->f_ffree = 0xFFFFFFFF;
    buffer->f_fsid = (unsigned long)device->clientHandle;
    buffer->f_namemax = 255;
    r->_errno = savedErrno;
    return 0;
}
