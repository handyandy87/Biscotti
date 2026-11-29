/*
 * malloc for everything an app links, in place of newlib's: dlmalloc 2.8.6, which fetch.sh gets
 * into src/, over the sbrk heap wut sets up. newlib's malloc keeps each size range's free chunks in
 * a list it walks to find a fit, so a heap with tens of thousands of holes makes every malloc and
 * free take tens of microseconds. dlmalloc keeps the bigger free chunks in trees by size. wut points
 * coreinit's default heap at memalign and free, so that comes here too.
 *
 * The lock stays newlib's, which wut makes an uninterruptible spinlock. It works before any
 * constructor runs and from code that allocates with interrupts off, and it's recursive, which
 * dlmalloc needs when it takes the lock around growing the heap while holding it for the call.
 * Interrupts stay off on the calling core, and other callers spin, for as long as dlmalloc holds
 * it, so what it does under the lock matters. realloc copies with the lock released.
 */

#include <errno.h>
#include <malloc.h>
#include <reent.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "wiiucompat.h"

#ifdef __WIIU__
#include <coreinit/debug.h>
#define REPORT OSReport
#else
#include <stdio.h>
#define REPORT(...) fprintf(stderr, __VA_ARGS__)
#endif

#define USE_DL_PREFIX 1
#define USE_LOCKS 2
#define USE_SPIN_LOCKS 0
#define LACKS_SCHED_H 1
#define MLOCK_T int
#define INITIAL_LOCK(lock) (*(lock) = 0)
#define DESTROY_LOCK(lock) (0)
#define ACQUIRE_LOCK(lock) (__malloc_lock(_REENT), 0)
#define RELEASE_LOCK(lock) __malloc_unlock(_REENT)
#define TRY_LOCK(lock) (__malloc_lock(_REENT), 1)
#define ACQUIRE_MALLOC_GLOBAL_LOCK() __malloc_lock(_REENT);
#define RELEASE_MALLOC_GLOBAL_LOCK() __malloc_unlock(_REENT);

// Only wut's sbrk heap, which grows in place.
#define HAVE_MMAP 0
#define HAVE_MREMAP 0
#define HAVE_MORECORE 1
#define MORECORE_CONTIGUOUS 1
#define malloc_getpagesize ((size_t)4096U)
#define DEFAULT_GRANULARITY ((size_t)256U * 1024U)
#define DEFAULT_TRIM_THRESHOLD ((size_t)4U * 1024U * 1024U)
// newlib's struct mallinfo, which has the same fields, and dlmalloc's own mallopt numbers.
#define STRUCT_MALLINFO_DECLARED 1
#undef M_TRIM_THRESHOLD
#undef M_MMAP_THRESHOLD

// A free of something that isn't an allocated chunk, or a chunk whose neighbors' headers are broken:
// dlmalloc aborts. After wiiu_malloc_exiting() the app is on its way out and the system takes the
// whole heap back, so it says so in the log and carries on, and from then on free() leaks, since the
// heap can't be trusted. Before that it still aborts.
static int exiting;
static int heapBroken;
static size_t heapErrors;
// The caller of the free() or realloc() that's running, for the log line.
static void* freeCaller;

static void heapError(const char* what, void* where)
{
    heapErrors++;
    REPORT("malloc: %s at %p, the last free() from %p, %s\n", what, where, freeCaller,
        exiting ? "the app is exiting, so it leaks this and every later free" : "aborting");
    if (!exiting)
        abort();
    heapBroken = 1;
}

#define USAGE_ERROR_ACTION(m, p) heapError("bad free", (p))
#define CORRUPTION_ERROR_ACTION(m) heapError("broken heap", (m))

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#include "malloc-2.8.6.c"
#pragma GCC diagnostic pop

// Everything newlib's own malloc defines, the reentrant entry points included, so none of its
// pieces get linked next to these.

// Bytes in allocated chunks, headers included: what mallinfo's uordblks comes to without walking
// the heap. Changed with the lock held, so the allocating calls take it around dlmalloc's own
// (it's recursive). A reader on another core takes the aligned word without it.
static size_t inUse;

static size_t chunkBytes(void* block)
{
    return chunksize(mem2chunk(block));
}

static void* counted(void* block)
{
    if (block)
        inUse += chunkBytes(block);
    return block;
}

// JavaScriptCore's heap blocks are 16 KiB, aligned to 16 KiB. dlmalloc keeps an 8 byte header in front
// of every chunk, so each such block takes a 16,392 byte chunk and the next aligned spot is 32 KiB on,
// which leaves a 16,376 byte hole between every two blocks until small allocations fill it. With the
// pool on (wiiu_malloc_block_pool), memalign(16 KiB, 16 KiB) takes blocks from 1 MiB slabs instead,
// one hole per slab. The pool starts off here; the engine turns it on. A freed block goes on a list
// the next request reuses, and a block dlmalloc handed out before the pool was on is never in a
// slab, so free() sends it back to dlmalloc. A slab goes back to dlmalloc when every block in it is
// on the list and either a malloc, memalign or refill fails, after which the failed call runs once
// more, or wiiu_malloc_pool_trim is called. So the pool never makes a request fail that would
// succeed without it. One live block pins
// its slab, so the worst case is 1 MiB held per live block. All of it runs with the malloc lock held.
#define POOL_BLOCK ((size_t)16384)
#define POOL_SLAB_BLOCKS 64
#define POOL_SLAB_BYTES (POOL_BLOCK * POOL_SLAB_BLOCKS)
#define POOL_MAX_SLABS 1024
// One bit per block over the first 1 GiB of the heap.
#define POOL_MAP_BITS ((size_t)65536)

// A listed block holds its links in its own first bytes.
struct poolNode {
    struct poolNode* next;
    struct poolNode* prev;
};

static int poolOn;
static struct poolNode* poolList;
static size_t poolListed;
static char* poolSlabs[POOL_MAX_SLABS];
// How many of each slab's blocks are on the list, parallel to poolSlabs.
static uint8_t poolSlabFree[POOL_MAX_SLABS];
static size_t poolSlabCount;
static uint32_t poolMap[POOL_MAP_BITS / 32];

// A block from a slab. Cheap to refuse: no slabs, or not 16 KiB aligned.
static int poolOwns(void* block)
{
    if (!poolSlabCount || ((size_t)block & (POOL_BLOCK - 1)))
        return 0;
    size_t base = (size_t)_gm_.seg.base;
    if ((size_t)block < base)
        return 0;
    size_t index = ((size_t)block - base) / POOL_BLOCK;
    return index < POOL_MAP_BITS && (poolMap[index / 32] >> (index % 32) & 1);
}

static void poolMark(char* block, int owned)
{
    size_t index = ((size_t)block - (size_t)_gm_.seg.base) / POOL_BLOCK;
    if (owned)
        poolMap[index / 32] |= 1u << (index % 32);
    else
        poolMap[index / 32] &= ~(1u << (index % 32));
}

// The slab holding block, or its place in the sorted table if there isn't one, as a negative index.
static long poolFind(char* block)
{
    long low = 0, high = (long)poolSlabCount - 1;
    while (low <= high) {
        long mid = (low + high) / 2;
        if (block < poolSlabs[mid])
            high = mid - 1;
        else if (block >= poolSlabs[mid] + POOL_SLAB_BYTES)
            low = mid + 1;
        else
            return mid;
    }
    return -1 - low;
}

static void poolPush(void* block)
{
    struct poolNode* node = block;
    node->prev = 0;
    node->next = poolList;
    if (poolList)
        poolList->prev = node;
    poolList = node;
    ++poolListed;
    ++poolSlabFree[poolFind(block)];
}

static void poolUnlink(struct poolNode* node)
{
    if (node->prev)
        node->prev->next = node->next;
    else
        poolList = node->next;
    if (node->next)
        node->next->prev = node->prev;
    --poolListed;
    --poolSlabFree[poolFind((char*)node)];
}

static int poolAddSlab(char* slab)
{
    if (poolSlabCount == POOL_MAX_SLABS || (size_t)slab < (size_t)_gm_.seg.base
        || ((size_t)slab - (size_t)_gm_.seg.base) / POOL_BLOCK + POOL_SLAB_BLOCKS > POOL_MAP_BITS)
        return 0;
    long place = -1 - poolFind(slab);
    for (long i = (long)poolSlabCount; i > place; --i) {
        poolSlabs[i] = poolSlabs[i - 1];
        poolSlabFree[i] = poolSlabFree[i - 1];
    }
    poolSlabs[place] = slab;
    poolSlabFree[place] = 0;
    ++poolSlabCount;
    for (size_t i = POOL_SLAB_BLOCKS; i-- > 0;) {
        poolMark(slab + i * POOL_BLOCK, 1);
        poolPush(slab + i * POOL_BLOCK);
    }
    return 1;
}

// Gives back every slab with all its blocks listed. Nonzero if there was one. The free counts find
// them without touching the list, and each block of a whole slab leaves it in constant time, so the
// lock is held for the slabs' number plus 64 unlinks per slab given back.
static int poolTrim(void)
{
    if (!poolSlabCount || poolListed < POOL_SLAB_BLOCKS)
        return 0;
    size_t kept = 0;
    for (size_t i = 0; i < poolSlabCount; i++) {
        char* slab = poolSlabs[i];
        if (poolSlabFree[i] != POOL_SLAB_BLOCKS) {
            poolSlabs[kept] = slab;
            poolSlabFree[kept++] = poolSlabFree[i];
            continue;
        }
        for (size_t b = 0; b < POOL_SLAB_BLOCKS; b++) {
            struct poolNode* node = (struct poolNode*)(slab + b * POOL_BLOCK);
            if (node->prev)
                node->prev->next = node->next;
            else
                poolList = node->next;
            if (node->next)
                node->next->prev = node->prev;
            --poolListed;
            poolMark(slab + b * POOL_BLOCK, 0);
        }
        inUse -= chunkBytes(slab);
        dlfree(slab);
    }
    int gaveBack = kept != poolSlabCount;
    poolSlabCount = kept;
    return gaveBack;
}

// A block from the pool, refilling it from dlmalloc when the list is empty. NULL if dlmalloc has no
// room for a slab, which leaves the caller to ask for one block the plain way.
static void* poolTake(void)
{
    if (!poolList) {
        char* slab = counted(dlmemalign(POOL_BLOCK, POOL_SLAB_BYTES));
        if (!slab)
            return 0;
        if (!poolAddSlab(slab)) {
            inUse -= chunkBytes(slab);
            dlfree(slab);
            return 0;
        }
    }
    void* block = poolList;
    poolUnlink(poolList);
    return block;
}

// wiiu_malloc_reserve's block, outside inUse.
static void* reserve;
static size_t reserveReleases;

// Frees something before a failed call runs once more: the pool's whole slabs first, then the
// reserve. Zero when nothing is left to free.
static int makeRoom(void)
{
    if (poolTrim())
        return 1;
    if (!reserve)
        return 0;
    dlfree(reserve);
    reserve = 0;
    __atomic_store_n(&reserveReleases, reserveReleases + 1, __ATOMIC_RELAXED);
    return 1;
}

void* malloc(size_t size)
{
    __malloc_lock(_REENT);
    void* block = counted(dlmalloc(size));
    while (!block && makeRoom())
        block = counted(dlmalloc(size));
    __malloc_unlock(_REENT);
    return block;
}

void free(void* block)
{
    if (!block)
        return;
    __malloc_lock(_REENT);
    freeCaller = __builtin_return_address(0);
    if (heapBroken) {
        // Leaked: the heap broke while exiting.
    } else if (poolOwns(block))
        poolPush(block);
    else {
        inUse -= chunkBytes(block);
        dlfree(block);
    }
    __malloc_unlock(_REENT);
}

void* calloc(size_t count, size_t size)
{
    __malloc_lock(_REENT);
    void* block = counted(dlcalloc(count, size));
    while (!block && makeRoom())
        block = counted(dlcalloc(count, size));
    __malloc_unlock(_REENT);
    return block;
}

// Unlocked around dlrealloc, which copies with the lock released. The caller owns block, so its size
// can't change under the read.
void* realloc(void* block, size_t size)
{
    if (block && poolOwns(block)) {
        // Not something the engine does to a heap block, but the block has no chunk header to resize.
        void* moved = size ? malloc(size) : 0;
        if (moved)
            memcpy(moved, block, size < POOL_BLOCK ? size : POOL_BLOCK);
        if (moved || !size)
            free(block);
        return moved;
    }
    size_t before = block ? chunkBytes(block) : 0;
    void* moved = dlrealloc(block, size);
    __malloc_lock(_REENT);
    while (!moved && size && makeRoom()) {
        __malloc_unlock(_REENT);
        moved = dlrealloc(block, size);
        __malloc_lock(_REENT);
    }
    if (moved)
        inUse += chunkBytes(moved) - before;
#ifdef REALLOC_ZERO_BYTES_FREES
    else if (block && !size)
        inUse -= before;
#endif
    __malloc_unlock(_REENT);
    return moved;
}

void* memalign(size_t alignment, size_t size)
{
    __malloc_lock(_REENT);
    void* block = 0;
    if (poolOn && alignment == POOL_BLOCK && size == POOL_BLOCK)
        block = poolTake();
    if (!block) {
        block = counted(dlmemalign(alignment, size));
        while (!block && makeRoom())
            block = counted(dlmemalign(alignment, size));
    }
    __malloc_unlock(_REENT);
    return block;
}

void* valloc(size_t size)
{
    __malloc_lock(_REENT);
    void* block = counted(dlvalloc(size));
    while (!block && makeRoom())
        block = counted(dlvalloc(size));
    __malloc_unlock(_REENT);
    return block;
}

void* pvalloc(size_t size)
{
    __malloc_lock(_REENT);
    void* block = counted(dlpvalloc(size));
    while (!block && makeRoom())
        block = counted(dlpvalloc(size));
    __malloc_unlock(_REENT);
    return block;
}

size_t malloc_usable_size(void* block)
{
    return block && poolOwns(block) ? POOL_BLOCK : dlmalloc_usable_size(block);
}

struct mallinfo mallinfo(void)
{
    return dlmallinfo();
}

void malloc_stats(void)
{
    dlmalloc_stats();
}

int mallopt(int parameter, int value)
{
    return dlmallopt(parameter, value);
}

int malloc_trim(size_t pad)
{
    return dlmalloc_trim(pad);
}

void* _malloc_r(struct _reent* reent, size_t size)
{
    (void)reent;
    return malloc(size);
}

void _free_r(struct _reent* reent, void* block)
{
    (void)reent;
    free(block);
}

void* _calloc_r(struct _reent* reent, size_t count, size_t size)
{
    (void)reent;
    return calloc(count, size);
}

void* _realloc_r(struct _reent* reent, void* block, size_t size)
{
    (void)reent;
    return realloc(block, size);
}

void* _memalign_r(struct _reent* reent, size_t alignment, size_t size)
{
    (void)reent;
    return memalign(alignment, size);
}

void* _valloc_r(struct _reent* reent, size_t size)
{
    (void)reent;
    return valloc(size);
}

void* _pvalloc_r(struct _reent* reent, size_t size)
{
    (void)reent;
    return pvalloc(size);
}

size_t _malloc_usable_size_r(struct _reent* reent, void* block)
{
    (void)reent;
    return malloc_usable_size(block);
}

struct mallinfo _mallinfo_r(struct _reent* reent)
{
    (void)reent;
    return dlmallinfo();
}

void _malloc_stats_r(struct _reent* reent)
{
    (void)reent;
    dlmalloc_stats();
}

int _mallopt_r(struct _reent* reent, int parameter, int value)
{
    (void)reent;
    return dlmallopt(parameter, value);
}

int _malloc_trim_r(struct _reent* reent, size_t pad)
{
    (void)reent;
    return dlmalloc_trim(pad);
}

void wiiu_malloc_exiting(void)
{
    __malloc_lock(_REENT);
    if (!exiting)
        REPORT("malloc: exiting, a bad free from here on is logged and leaked\n");
    exiting = 1;
    __malloc_unlock(_REENT);
}

size_t wiiu_malloc_heap_errors(void)
{
    return __atomic_load_n(&heapErrors, __ATOMIC_RELAXED);
}

size_t wiiu_malloc_in_use(void)
{
    return __atomic_load_n(&inUse, __ATOMIC_RELAXED);
}

size_t wiiu_malloc_arena(void)
{
    return __atomic_load_n(&_gm_.footprint, __ATOMIC_RELAXED);
}

void* wiiu_malloc_heap_start(void)
{
    return __atomic_load_n(&_gm_.seg.base, __ATOMIC_RELAXED);
}

void wiiu_malloc_block_pool(int on)
{
    __malloc_lock(_REENT);
    poolOn = on != 0;
    __malloc_unlock(_REENT);
}

size_t wiiu_malloc_pool_trim(void)
{
    __malloc_lock(_REENT);
    size_t before = inUse;
    poolTrim();
    size_t freed = before - inUse;
    __malloc_unlock(_REENT);
    return freed;
}

int wiiu_malloc_reserve(size_t bytes)
{
    __malloc_lock(_REENT);
    if (reserve && !bytes) {
        dlfree(reserve);
        reserve = 0;
    } else if (!reserve && bytes)
        reserve = dlmalloc(bytes);
    int held = reserve != 0;
    __malloc_unlock(_REENT);
    return held;
}

size_t wiiu_malloc_reserve_releases(void)
{
    return __atomic_load_n(&reserveReleases, __ATOMIC_RELAXED);
}

// The only place in an app or the engine that walks the heap, and it does nothing unless
// MEMORY_STATS_WALK=1. check-heap-walks.py keeps every other walk out of the sources.
int wiiu_malloc_survey(struct wiiu_malloc_survey* survey)
{
    struct wiiu_malloc_survey found = { 0 };
    const char* enabled = getenv("MEMORY_STATS_WALK");
    if (!enabled || enabled[0] != '1' || enabled[1]) {
        *survey = found;
        return 0;
    }
    static int told;
    if (!__atomic_exchange_n(&told, 1, __ATOMIC_RELAXED))
        REPORT("malloc: MEMORY_STATS_WALK=1, walking the heap with interrupts off, which distorts audio\n");
    __malloc_lock(_REENT);
    mstate m = gm;
    if (is_initialized(m)) {
        found.arena = m->footprint;
        found.top = m->topsize;
        for (msegmentptr seg = &m->seg; seg; seg = seg->next) {
            mchunkptr q = align_as_chunk(seg->base);
            while (segment_holds(seg, q) && q != m->top && q->head != FENCEPOST_HEAD) {
                size_t size = chunksize(q);
                if (!is_inuse(q)) {
                    ++found.freeChunks;
                    found.freeBytes += size;
                    if (size > found.largest)
                        found.largest = size;
                    if (size < 32768)
                        found.freeUnder32K += size;
                    if (size >= 15360 && size < 17408)
                        ++found.holes16K;
                }
                q = next_chunk(q);
            }
        }
        found.poolSlabs = poolSlabCount;
        found.poolFree = poolListed;
    }
    __malloc_unlock(_REENT);
    *survey = found;
    return 1;
}

// clock.c's time() runs inside dlmalloc's setup, which reads it for its magic, and it only decides
// the console's UTC offset, which can allocate, once this says yes.
int wiiu_malloc_ready(void)
{
    return __atomic_load_n(&mparams.magic, __ATOMIC_RELAXED) != 0;
}

// The block pool's slabs and the blocks on its free list, read without the lock, so from another
// thread the two can be a call apart. The slabs are in wiiu_malloc_in_use whole.
void wiiu_malloc_pool_counts(size_t* slabs, size_t* freeBlocks)
{
    *slabs = __atomic_load_n(&poolSlabCount, __ATOMIC_RELAXED);
    *freeBlocks = __atomic_load_n(&poolListed, __ATOMIC_RELAXED);
}

// Every app links this file ahead of libwut, so this takes clock.c's gettimeofday and
// clock_gettime in with it, in place of wut's.
struct timeval;
struct timezone;
extern int __wut_gettod_r(struct _reent* reent, struct timeval* time, struct timezone* zone);
__attribute__((used)) static int (*const keepClock)(struct _reent*, struct timeval*, struct timezone*) = __wut_gettod_r;
