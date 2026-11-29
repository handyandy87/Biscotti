// memalign for the Mac checks, over posix_memalign.

#pragma once

#include <cstdlib>

inline void* memalign(size_t alignment, size_t size)
{
    void* block = nullptr;
    return posix_memalign(&block, alignment, size) ? nullptr : block;
}
