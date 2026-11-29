// newlib's memalign, for files.c on the Mac.
#pragma once

#include <stdlib.h>

static inline void* memalign(size_t alignment, size_t size)
{
    void* memory;
    return posix_memalign(&memory, alignment, size) ? NULL : memory;
}
