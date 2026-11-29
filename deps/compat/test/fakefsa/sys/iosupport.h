// The part of newlib's devoptab_t that fileops.c and files.c call, for the Mac tests.
#pragma once

#include <reent.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/types.h>

typedef struct {
    int device;
    void* dirStruct;
} DIR_ITER;

typedef struct {
    const char* name;
    int structSize;
    int (*open_r)(struct _reent* r, void* fileStruct, const char* path, int flags, int mode);
    int (*close_r)(struct _reent* r, void* fd);
    ssize_t (*write_r)(struct _reent* r, void* fd, const char* ptr, size_t len);
    ssize_t (*read_r)(struct _reent* r, void* fd, char* ptr, size_t len);
    off_t (*seek_r)(struct _reent* r, void* fd, off_t pos, int dir);
    int (*fstat_r)(struct _reent* r, void* fd, struct stat* st);
    int (*stat_r)(struct _reent* r, const char* file, struct stat* st);
    int (*unlink_r)(struct _reent* r, const char* name);
    int (*rename_r)(struct _reent* r, const char* oldName, const char* newName);
    int (*statvfs_r)(struct _reent* r, const char* path, struct statvfs* buf);
    int (*ftruncate_r)(struct _reent* r, void* fd, off_t len);
    int (*fsync_r)(struct _reent* r, void* fd);
    void* deviceData;
    int (*rmdir_r)(struct _reent* r, const char* name);
    int dirStateSize;
    DIR_ITER* (*diropen_r)(struct _reent*, DIR_ITER*, const char*);
    int (*dirnext_r)(struct _reent*, DIR_ITER*, char*, struct stat*);
    int (*dirclose_r)(struct _reent*, DIR_ITER*);
} devoptab_t;

extern const devoptab_t* devoptab_list[];
int FindDevice(const char* name);
