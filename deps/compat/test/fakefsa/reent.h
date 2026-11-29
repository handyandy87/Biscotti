// The two fields of newlib's reent that a file device uses, and the calls fileops.c and files.c
// make through it, for the Mac tests.
#pragma once

#include <sys/types.h>

struct _reent {
    int _errno;
    void* deviceData;
};

struct _reent* testReent(void);
#define _REENT testReent()

off_t _lseek_r(struct _reent* r, int fd, off_t offset, int whence);
int _rename_r(struct _reent* r, const char* from, const char* to);
