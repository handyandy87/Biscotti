/*
 * OSAllocator for the Wii U. An app can't map, reserve or protect pages of its own here, so
 * every reservation is a plain allocation from the heap, committed from the start, the same
 * way the MorphOS port does it. commit, decommit and protect have nothing to do.
 */

#include "config.h"
#include <wtf/OSAllocator.h>

#include <malloc.h>
#include <stdlib.h>
#include <wtf/Assertions.h>

namespace WTF {

void* OSAllocator::tryReserveAndCommit(size_t bytes, Usage, bool, bool, bool, bool)
{
    return malloc(bytes);
}

void* OSAllocator::tryReserveUncommitted(size_t bytes, Usage usage, bool writable, bool executable, bool jitCageEnabled, bool includesGuardPages)
{
    return tryReserveAndCommit(bytes, usage, writable, executable, jitCageEnabled, includesGuardPages);
}

void* OSAllocator::reserveUncommitted(size_t bytes, Usage usage, bool writable, bool executable, bool jitCageEnabled, bool includesGuardPages)
{
    void* result = tryReserveUncommitted(bytes, usage, writable, executable, jitCageEnabled, includesGuardPages);
    RELEASE_ASSERT(result);
    return result;
}

void* OSAllocator::tryReserveUncommittedAligned(size_t bytes, size_t alignment, Usage, bool, bool, bool, bool)
{
    return memalign(alignment, bytes);
}

void* OSAllocator::reserveAndCommit(size_t bytes, Usage usage, bool writable, bool executable, bool jitCageEnabled, bool includesGuardPages)
{
    void* result = tryReserveAndCommit(bytes, usage, writable, executable, jitCageEnabled, includesGuardPages);
    RELEASE_ASSERT(result);
    return result;
}

void OSAllocator::commit(void*, size_t, bool, bool)
{
}

void OSAllocator::decommit(void*, size_t)
{
}

void OSAllocator::hintMemoryNotNeededSoon(void*, size_t)
{
}

void OSAllocator::releaseDecommitted(void* address, size_t)
{
    free(address);
}

bool OSAllocator::tryProtect(void*, size_t, bool, bool)
{
    return true;
}

void OSAllocator::protect(void*, size_t, bool, bool)
{
}

} // namespace WTF
