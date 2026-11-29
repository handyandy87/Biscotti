/*
 * POSIX calls that newlib declares but wut doesn't implement, for the libraries that use them.
 */

#include <errno.h>
#include <malloc.h>
#include <stdlib.h>
#include <sys/types.h>
#include <unistd.h>

int posix_memalign(void** result, size_t alignment, size_t size)
{
    if (!alignment || (alignment & (alignment - 1)) || alignment % sizeof(void*))
        return EINVAL;
    void* memory = memalign(alignment, size);
    if (!memory)
        return ENOMEM;
    *result = memory;
    return 0;
}

// An app runs as nobody in particular; OpenSSL only asks to see if it's setuid.
uid_t getuid(void)
{
    return 0;
}

uid_t geteuid(void)
{
    return 0;
}

gid_t getgid(void)
{
    return 0;
}

gid_t getegid(void)
{
    return 0;
}

// Files on the SD card have no owner to change. SQLite asks when the app runs as uid 0.
int fchown(int fd, uid_t owner, gid_t group)
{
    (void)fd;
    (void)owner;
    (void)group;
    return 0;
}

// newlib has random() and srandom() but not the calls that swap its state. fontconfig wraps
// random() in them; one shared state does for what they're used for here.
char* initstate(unsigned seed, char* state, size_t size)
{
    (void)size;
    srandom(seed);
    return state;
}

char* setstate(char* state)
{
    return state;
}
