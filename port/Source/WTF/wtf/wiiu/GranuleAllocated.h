/*
 * Keeps a lock word off a 32-byte reservation granule that another core stores into. Espresso
 * reserves 32 bytes for lwarx, and a store from another core anywhere in them ends the
 * reservation, so a lock sharing its granule with fields other threads write retries its stwcx.
 * for as long as they keep writing.
 *
 * With WEBKIT_GRANULE_PAD defined, WTF_GRANULE_ALIGNED(n) is alignas(n), and
 * WTF_MAKE_GRANULE_ALLOCATED(name) gives the class an operator new that returns memory aligned
 * to the class's own alignment. It replaces the class's fast allocation macro, since those take
 * memory from malloc 8-byte aligned whatever the class asks for. Without WEBKIT_GRANULE_PAD both
 * are nothing.
 *
 * No other WTF header comes in here, so the Mac tests build it on its own.
 */

#pragma once

#include <stddef.h>
#include <stdlib.h>

namespace WTF {

// On the console posix_memalign is libwiiucompat's dlmalloc, and free takes the block back like
// any other.
inline void* granuleAlignedMalloc(size_t alignment, size_t size)
{
    void* memory = nullptr;
    if (posix_memalign(&memory, alignment, size))
        abort();
    return memory;
}

} // namespace WTF

#if defined(WEBKIT_GRANULE_PAD)

#define WTF_GRANULE_ALIGNED(n) alignas(n)

#define WTF_MAKE_GRANULE_ALLOCATED(name) \
public: \
    void* operator new(size_t, void* p) { return p; } \
    void* operator new(size_t size) { return ::WTF::granuleAlignedMalloc(alignof(name), size); } \
    void operator delete(void* p) { free(p); } \
    using WTFIsFastMallocAllocated = int; \
private: \
    using __thisIsHereToForceASemicolonAfterThisMacro [[maybe_unused]] = int

#else

#define WTF_GRANULE_ALIGNED(n)
#define WTF_MAKE_GRANULE_ALLOCATED(name) \
    using __thisIsHereToForceASemicolonAfterThisMacro [[maybe_unused]] = int

#endif
