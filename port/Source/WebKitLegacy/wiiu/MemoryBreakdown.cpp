/*
 * The `memory: by kind` line, from counters the owners keep as they go: no heap walk.
 */

#include "WebKit.h"
#include "MemoryBreakdown.h"

#include <JavaScriptCore/ExecutableAllocator.h>
#include <JavaScriptCore/HeapInlines.h>
#include <JavaScriptCore/MarkedSpace.h>
#include <JavaScriptCore/VM.h>
#include <WebCore/BackForwardCache.h>
#include <WebCore/CommonVM.h>
#include <WebCore/GLESWiiU.h>
#include <WebCore/MemoryCache.h>
#include <coreinit/debug.h>
#include <cstdio>
#include <cstdlib>
#include <wiiucompat.h>
#include <wtf/MonotonicTime.h>
#include <wtf/wiiu/MemoryWatchdog.h>

// libwiiucompat's block pool: slabs held and blocks on its free list, one load each.
extern "C" void wiiu_malloc_pool_counts(size_t* slabs, size_t* freeBlocks);

namespace Biscotti {

static MemoryBreakdownConfig s_config;
static unsigned s_seconds;
static BreakdownSchedule s_schedule { MemoryBreakdownConfig { }, 0 };

void memoryBreakdownStart()
{
    s_config = MemoryBreakdownConfig::read(getenv, wiiu_diag_trace_enabled(nullptr));
    s_seconds = MemoryWatchdogConfig::read(getenv, wiiu_diag_trace_enabled(nullptr)).logSeconds;
    s_schedule = BreakdownSchedule(s_config, s_seconds);
    if (!s_config.events) {
        OSReport("memory: by kind off (WEBKIT_MEMORY_BREAKDOWN=1 for reports)\n");
        return;
    }
    if (s_config.periodic && s_seconds)
        OSReport("memory: by kind after start, when a memory line crosses a release line, around releases and every %u s (WEBKIT_MEMORY_BREAKDOWN=1)\n", s_seconds);
    else
        OSReport("memory: by kind after start, when a memory line crosses a release line and around releases (WEBKIT_MEMORY_BREAKDOWN=1 adds one every %u s, 0 turns them off)\n", s_seconds);
}

void memoryBreakdownService()
{
    if (!s_config.events)
        return;
    auto why = s_schedule.next(MonotonicTime::now().secondsSinceEpoch().value(), memoryWatchdogTakeBreakdownRequest());
    if (why != BreakdownWhy::None)
        memoryBreakdownLog(why);
}

void memoryBreakdownLog(BreakdownWhy why)
{
    if (!s_config.events)
        return;
    // JavaScriptCore's cells: what its blocks and big single allocations take now, which grows
    // between collections, and the memory outside the heap its objects hold (array buffers, and
    // what DOM wrappers report).
    size_t cells = 0, outside = 0, afterEden = 0, afterFull = 0;
    if (auto* vm = WebCore::commonVMOrNull()) {
        auto& heap = vm->heap;
        cells = heap.objectSpace().capacity();
        outside = heap.extraMemorySize();
        afterEden = heap.sizeAfterLastEdenCollection();
        afterFull = heap.sizeAfterLastFullCollection();
    }

    size_t slabs = 0, freeBlocks = 0;
    wiiu_malloc_pool_counts(&slabs, &freeBlocks);

    // A walk of the cache's resource list, not of the heap. Images' size includes what's decoded.
    auto& cache = WebCore::MemoryCache::singleton();
    auto statistics = cache.getStatistics();

    auto inUse = mib(wiiu_malloc_in_use());
    auto js = mib(cells);
    auto jsOutside = mib(outside);
    auto eden = mib(afterEden);
    auto full = mib(afterFull);
    auto slabBytes = mib(static_cast<uint64_t>(slabs) * 64 * 16384);
    auto poolFree = mib(static_cast<uint64_t>(freeBlocks) * 16384);
    auto cached = mib(cache.size());
    auto images = mib(statistics.images.size);
    auto decoded = mib(statistics.images.decodedSize);
    auto layers = mib(WebCore::GLESWiiU::counts().memory);
    auto jit = mib(JSC::ExecutableAllocator::committedByteCount());

    OSReport("memory: by kind: malloc %u.%u MiB; JS cells %u.%u MiB (%u.%u after the last collection, %u.%u after the last full one), "
        "%u.%u MiB outside the JS heap; block pool %u.%u MiB in slabs, %u.%u MiB of it free; memory cache %u.%u MiB, "
        "images %d of %u.%u MiB, %u.%u MiB of it decoded; back/forward %u pages; layers' GPU memory %u.%u MiB; JIT code %u.%u MiB; why: %s\n",
        inUse.whole, inUse.tenth, js.whole, js.tenth, eden.whole, eden.tenth, full.whole, full.tenth,
        jsOutside.whole, jsOutside.tenth, slabBytes.whole, slabBytes.tenth, poolFree.whole, poolFree.tenth,
        cached.whole, cached.tenth, statistics.images.count, images.whole, images.tenth, decoded.whole, decoded.tenth,
        WebCore::BackForwardCache::singleton().pageCount(), layers.whole, layers.tenth, jit.whole, jit.tenth, breakdownWhyName(why));
}

} // namespace Biscotti
