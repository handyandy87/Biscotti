// Mac check for libwiiucompat's malloc in-use count: 400,000 random mallocs, frees, reallocs,
// callocs, memaligns and vallocs, with wiiu_malloc_in_use against mallinfo's walk of the heap every
// 1,000, and the lock released after every call. malloc.c is built with its names prefixed t_ (see
// the Makefile's malloc-count-test) over a 64 MiB static arena.
//   malloc-count-test          the random run, once with the 16 KiB block pool off and once on
//   malloc-count-test plain    memalign(16 KiB, 16 KiB) until it fails, pool off, and what's left
//   malloc-count-test pool     the same with the pool on, then the pool's reuse and trim paths
//   malloc-count-test gate     wiiu_malloc_survey walks only with MEMORY_STATS_WALK=1
//   malloc-count-test reserve  1 MiB mallocs past the reserve, which a failed request takes
//   malloc-count-test exit     a double free after wiiu_malloc_exiting, logged and leaked, not an abort
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stddef.h>
#include "malloc.h"
struct _reent;
static int depth;
void __malloc_lock(struct _reent* r) { (void)r; depth++; }
void __malloc_unlock(struct _reent* r) { (void)r; depth--; }
int __wut_gettod_r(struct _reent* r, void* a, void* b) { (void)r; (void)a; (void)b; return 0; }
static char arena[1 << 30] __attribute__((aligned(4096)));
static size_t top;
static size_t limit = 64 << 20;
void* fake_morecore(ptrdiff_t n) { if (n < 0) { top += n; return arena + top; } if (top + n > limit) return (void*)-1; void* p = arena + top; top += n; return p; }
void* t_malloc(size_t); void t_free(void*); void* t_calloc(size_t, size_t); void* t_realloc(void*, size_t); void* t_memalign(size_t, size_t);
void* t_valloc(size_t);
struct mallinfo t_mallinfo(void);
size_t wiiu_malloc_in_use(void);
size_t wiiu_malloc_arena(void);
void* wiiu_malloc_heap_start(void);
void wiiu_malloc_block_pool(int on);
size_t wiiu_malloc_pool_trim(void);
int wiiu_malloc_reserve(size_t bytes);
size_t wiiu_malloc_reserve_releases(void);
size_t t_usable(void*);
#include <string.h>
#include <time.h>
#include "wiiucompat.h"

#define BLOCK 16384
#define MAX_BLOCKS 8192
static void* blocks[MAX_BLOCKS];

static int check(int ok, const char* what)
{
    if (!ok)
        printf("FAIL: %s\n", what);
    return ok;
}

static void fill(unsigned char* block, unsigned tag)
{
    for (size_t i = 0; i < BLOCK; i += 64)
        block[i] = (unsigned char)(tag + i / 64);
    block[BLOCK - 1] = (unsigned char)tag;
}

static int intact(unsigned char* block, unsigned tag)
{
    for (size_t i = 0; i < BLOCK; i += 64)
        if (block[i] != (unsigned char)(tag + i / 64))
            return 0;
    return block[BLOCK - 1] == (unsigned char)tag;
}

static int takeBlocks(void)
{
    int n = 0;
    while (n < MAX_BLOCKS && (blocks[n] = t_memalign(BLOCK, BLOCK))) {
        if (!check(((size_t)blocks[n] & (BLOCK - 1)) == 0, "block aligned"))
            return -1;
        fill(blocks[n], (unsigned)n);
        n++;
    }
    return n;
}

static int plainMode(void)
{
    int n = takeBlocks();
    struct wiiu_malloc_survey s;
    wiiu_malloc_survey(&s);
    void* big = t_malloc(32800);
    printf("plain: %d blocks until memalign failed, arena %zu KiB, free %zu KiB in %zu chunks (%zu of 15-17 KiB), largest free %zu, malloc(32800) %s\n",
        n, s.arena / 1024, s.freeBytes / 1024, s.freeChunks, s.holes16K, s.largest, big ? "ok" : "NULL");
    return check(n > 1500 && n < 2100, "plain: about half the arena as blocks") && check(s.holes16K > (size_t)n - 8, "plain: a hole per block")
        && check(s.largest < 32768 && !big, "plain: nothing left for 32 KiB");
}

static int poolMode(void)
{
    wiiu_malloc_block_pool(1);
    int n = takeBlocks();
    struct wiiu_malloc_survey s;
    wiiu_malloc_survey(&s);
    printf("pool: %d blocks until memalign failed, arena %zu KiB, free %zu KiB in %zu chunks, slabs %zu, listed %zu\n", n, s.arena / 1024,
        s.freeBytes / 1024, s.freeChunks, s.poolSlabs, s.poolFree);
    if (!check(n >= 3900, "pool: nearly all the arena as blocks") || !check(s.freeChunks < 64, "pool: no holes"))
        return 0;
    for (int i = 0; i < n; i++)
        if (!check(intact(blocks[i], (unsigned)i), "pool: block contents") || !check(t_usable(blocks[i]) == BLOCK, "pool: usable size"))
            return 0;
    for (int i = 0; i < n; i++)
        for (int j = i + 1; j < i + 3 && j < n; j++)
            if (!check(blocks[i] != blocks[j], "pool: distinct"))
                return 0;
    // Free every other block and take them back: the list serves them with no new slab.
    size_t before = s.poolSlabs;
    for (int i = 0; i < n; i += 2)
        t_free(blocks[i]);
    for (int i = 0; i < n; i += 2) {
        blocks[i] = t_memalign(BLOCK, BLOCK);
        if (!check(blocks[i] != 0, "pool: reuse"))
            return 0;
        fill(blocks[i], (unsigned)i);
    }
    wiiu_malloc_survey(&s);
    if (!check(s.poolSlabs == before, "pool: reuse took no slab"))
        return 0;
    // One live block in every slab: a failed malloc can't give any slab back, and the blocks stay put.
    void* big = t_malloc(8 << 20);
    for (int i = 0; i < n; i++)
        if (i % 64 != 0)
            t_free(blocks[i]);
    big = t_malloc(8 << 20);
    wiiu_malloc_survey(&s);
    int whole = 1;
    for (int i = 0; i < n; i += 64)
        whole = whole && intact(blocks[i], (unsigned)i);
    printf("pool: one block live per slab: malloc(8 MiB) %s, slabs %zu\n", big ? "ok" : "NULL", s.poolSlabs);
    if (!check(!big && whole && s.poolSlabs == before, "pool: live slabs kept"))
        return 0;
    // Free the rest: the next failed malloc gives every slab back and then succeeds.
    for (int i = 0; i < n; i += 64)
        t_free(blocks[i]);
    big = t_malloc(40 << 20);
    wiiu_malloc_survey(&s);
    printf("pool: all blocks freed: malloc(40 MiB) %s, slabs %zu, listed %zu, in use %zu KiB\n", big ? "ok" : "NULL", s.poolSlabs, s.poolFree,
        wiiu_malloc_in_use() / 1024);
    if (!check(big && s.poolSlabs == 0 && s.poolFree == 0, "pool: trim on failure"))
        return 0;
    t_free(big);
    // realloc and free of a block, and the in-use count after the lot.
    void* a = t_memalign(BLOCK, BLOCK);
    fill(a, 5);
    unsigned char* r = t_realloc(a, 100);
    if (!check(r && r[0] == 5 && r[64] == 6, "pool: realloc copies"))
        return 0;
    t_free(r);
    size_t walked = t_mallinfo().uordblks, counted = wiiu_malloc_in_use();
    if (!check(walked == counted, "pool: in-use count matches mallinfo"))
        return 0;
    printf("pool: all passed\n");
    return 1;
}

static double nowMs(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

// The longest the malloc lock is held by a trim: a failing malloc with the pool's list at its
// largest (one live block per slab, so nothing to give back), then with every block listed.
static int lockMode(void)
{
    limit = 1 << 30;
    wiiu_malloc_block_pool(1);
    static void* held[65536];
    int n = 0;
    while (n < 65536 && (held[n] = t_memalign(BLOCK, BLOCK)))
        n++;
    for (int i = 0; i < n; i++)
        if (i % 64 != 0)
            t_free(held[i]);
    struct wiiu_malloc_survey s;
    wiiu_malloc_survey(&s);
    double start = nowMs();
    void* big = t_malloc((size_t)3 << 30);
    double none = nowMs() - start;
    printf("lock: %zu slabs, %zu blocks listed, failing malloc with nothing to give back: %.3f ms\n", s.poolSlabs, s.poolFree, none);
    for (int i = 0; i < n; i += 64)
        t_free(held[i]);
    start = nowMs();
    big = t_malloc(limit - (1 << 20));
    double all = nowMs() - start;
    wiiu_malloc_survey(&s);
    printf("lock: every block listed, failing malloc gives all slabs back: %.3f ms (slabs now %zu, big %s)\n", all, s.poolSlabs, big ? "ok" : "NULL");
    return check(none < 5.0 && all < 5.0, "lock: a trim holds the lock under 5 ms");
}

// Blocks taken before the pool is on go back to dlmalloc when freed after it, and pooled blocks
// freed after it's switched off go back to the pool.
static int switchMode(void)
{
    wiiu_malloc_block_pool(0);
    void* early[8];
    for (int i = 0; i < 8; i++) {
        early[i] = t_memalign(BLOCK, BLOCK);
        fill(early[i], (unsigned)i);
    }
    wiiu_malloc_block_pool(1);
    void* pooled[8];
    for (int i = 0; i < 8; i++) {
        pooled[i] = t_memalign(BLOCK, BLOCK);
        fill(pooled[i], (unsigned)i + 100);
    }
    struct wiiu_malloc_survey s;
    wiiu_malloc_survey(&s);
    size_t slabs = s.poolSlabs, listed = s.poolFree;
    size_t before = wiiu_malloc_in_use();
    for (int i = 0; i < 8; i++) {
        if (!check(intact(early[i], (unsigned)i) && t_usable(early[i]) >= BLOCK, "switch: early block intact"))
            return 0;
        t_free(early[i]);
    }
    wiiu_malloc_survey(&s);
    if (!check(s.poolFree == listed && s.poolSlabs == slabs && wiiu_malloc_in_use() < before, "switch: early blocks freed to dlmalloc, not the pool"))
        return 0;
    wiiu_malloc_block_pool(0);
    for (int i = 0; i < 8; i++) {
        if (!check(intact(pooled[i], (unsigned)i + 100), "switch: pooled block intact after switch off"))
            return 0;
        t_free(pooled[i]);
    }
    wiiu_malloc_survey(&s);
    if (!check(s.poolFree == listed + 8, "switch: pooled blocks freed to the pool"))
        return 0;
    void* again = t_memalign(BLOCK, BLOCK);
    wiiu_malloc_survey(&s);
    if (!check(s.poolFree == listed + 8 && again, "switch: off takes from dlmalloc, not the pool"))
        return 0;
    t_free(again);
    if (!check(t_mallinfo().uordblks == wiiu_malloc_in_use(), "switch: in-use count matches mallinfo"))
        return 0;
    printf("switch: all passed\n");
    return 1;
}

// What the apps log without a walk: in use and arena from the counters, free as their difference.
// They have to land within a few KiB of what mallinfo's walk reports.
static int near(size_t a, size_t b)
{
    return (a > b ? a - b : b - a) <= 4096;
}

static int counterFigures(const char* where)
{
    struct mallinfo walked = t_mallinfo();
    size_t inUse = wiiu_malloc_in_use(), arenaBytes = wiiu_malloc_arena();
    if (inUse != walked.uordblks || !near(arenaBytes, walked.arena) || !near(arenaBytes - inUse, walked.fordblks)) {
        printf("FAIL %s: in use %zu vs %zu, arena %zu vs %zu, free %zu vs %zu\n", where, inUse, walked.uordblks, arenaBytes, walked.arena,
            arenaBytes - inUse, walked.fordblks);
        return 0;
    }
    return 1;
}

// wiiu_malloc_survey walks only when MEMORY_STATS_WALK is exactly 1, and says nothing otherwise.
static int gateMode(void)
{
    struct wiiu_malloc_survey s;
    void* held = t_malloc(100000);
    const char* off[] = { 0, "", "0", "11", "yes" };
    for (int i = 0; i < 5; i++) {
        if (off[i])
            setenv("MEMORY_STATS_WALK", off[i], 1);
        else
            unsetenv("MEMORY_STATS_WALK");
        s.arena = 1;
        s.freeChunks = 1;
        if (!check(wiiu_malloc_survey(&s) == 0 && s.arena == 0 && s.freeChunks == 0, "gate: no walk unless the value is 1"))
            return 0;
    }
    setenv("MEMORY_STATS_WALK", "1", 1);
    if (!check(wiiu_malloc_survey(&s) == 1 && s.arena > 0, "gate: walks when set to 1") || !counterFigures("gate"))
        return 0;
    t_free(held);
    printf("gate: all passed\n");
    return 1;
}

// 1 MiB mallocs until one needs the reserve, which has to succeed, then until one fails, which has
// to come after the reserve's 8 MiB went to other requests. Then the reserve again with memory back.
static int reserveMode(void)
{
    if (!check(wiiu_malloc_reserve(8 << 20), "reserve: taken"))
        return 0;
    size_t held = t_mallinfo().uordblks - wiiu_malloc_in_use();
    if (!check(held >= 8 << 20 && held < (8 << 20) + 64, "reserve: not in the in-use count"))
        return 0;
    static void* big[128];
    int n = 0;
    while (n < 128 && !wiiu_malloc_reserve_releases() && (big[n] = t_malloc(1 << 20)))
        n++;
    int took = n;
    if (!check(wiiu_malloc_reserve_releases() == 1 && n > 0 && big[n - 1], "reserve: the request that took it got its memory"))
        return 0;
    while (n < 128 && (big[n] = t_malloc(1 << 20)))
        n++;
    printf("reserve: %d MiB before the reserve went, %d more after, releases %zu\n", took, n - took, wiiu_malloc_reserve_releases());
    if (!check(n - took >= 6 && n < 128, "reserve: its 8 MiB went to the next requests")
        || !check(wiiu_malloc_reserve_releases() == 1, "reserve: released once")
        || !check(t_mallinfo().uordblks == wiiu_malloc_in_use(), "reserve: count matches mallinfo after"))
        return 0;
    for (int i = 0; i < n; i++)
        t_free(big[i]);
    if (!check(wiiu_malloc_reserve(8 << 20), "reserve: taken again") || !check(!wiiu_malloc_reserve(0), "reserve: let go"))
        return 0;
    printf("reserve: all passed\n");
    return 1;
}

// A double free once the app is exiting: one heap error, no abort, and every free after it leaks.
static int exitMode(void)
{
    void* kept = t_malloc(4096);
    void* twice = t_malloc(256);
    t_free(twice);
    if (!check(wiiu_malloc_heap_errors() == 0, "exit: no errors before"))
        return 0;
    wiiu_malloc_exiting();
    t_free(twice);
    if (!check(wiiu_malloc_heap_errors() == 1, "exit: the double free is one error"))
        return 0;
    size_t used = wiiu_malloc_in_use();
    t_free(kept);
    if (!check(wiiu_malloc_in_use() == used, "exit: a free after it leaks"))
        return 0;
    printf("exit: all passed\n");
    return 1;
}

// Slabs left with every block free stay in use until a trim, which gives them all back and leaves
// slabs with a live block alone.
static int trimMode(void)
{
    wiiu_malloc_block_pool(1);
    size_t start = wiiu_malloc_in_use();
    static void* held[192];
    for (int i = 0; i < 192; i++)
        if (!check((held[i] = t_memalign(BLOCK, BLOCK)) != 0, "trim: block"))
            return 0;
    fill(held[130], 130);
    for (int i = 0; i < 192; i++)
        if (i != 130)
            t_free(held[i]);
    size_t freedInUse = wiiu_malloc_in_use();
    size_t trimmed = wiiu_malloc_pool_trim();
    struct wiiu_malloc_survey s;
    wiiu_malloc_survey(&s);
    printf("trim: 3 slabs, one block live: %zu KiB in use before the trim, %zu KiB trimmed, %zu slab left\n",
        (freedInUse - start) / 1024, trimmed / 1024, s.poolSlabs);
    if (!check(freedInUse - start >= (size_t)3 << 20, "trim: free slabs still counted before the trim")
        || !check(trimmed >= (size_t)2 << 20 && trimmed < (size_t)3 << 20, "trim: two whole slabs given back")
        || !check(s.poolSlabs == 1 && intact(held[130], 130), "trim: the live slab kept"))
        return 0;
    if (!check(wiiu_malloc_pool_trim() == 0, "trim: a second trim gives nothing"))
        return 0;
    t_free(held[130]);
    return check(wiiu_malloc_pool_trim() >= (size_t)1 << 20 && wiiu_malloc_in_use() <= start, "trim: last slab given back");
}

int main(int argc, char** argv)
{
    setenv("MEMORY_STATS_WALK", "1", 1);
    if (argc > 1 && !strcmp(argv[1], "gate"))
        return !gateMode();
    if (argc > 1 && !strcmp(argv[1], "reserve"))
        return !reserveMode();
    if (argc > 1 && !strcmp(argv[1], "exit"))
        return !exitMode();
    if (argc > 1 && !strcmp(argv[1], "switch"))
        return !switchMode();
    if (argc > 1 && !strcmp(argv[1], "lock"))
        return !lockMode();
    if (argc > 1 && !strcmp(argv[1], "plain"))
        return !plainMode();
    if (argc > 1 && !strcmp(argv[1], "pool"))
        return !poolMode();
    if (argc > 1 && !strcmp(argv[1], "trim"))
        return !trimMode();
    void* slots[4096] = { 0 };
    unsigned seed = 1;
    size_t mostSlabs = 0;
    for (int pass = 0; pass < 2; pass++) {
    wiiu_malloc_block_pool(pass);
    for (int i = 0; i < 400000; i++) {
        seed = seed * 1103515245 + 12345;
        unsigned k = (seed >> 8) % 4096, op = (seed >> 20) % 6;
        size_t size = ((seed >> 4) % 7 == 0) ? (seed % 300000) : (seed % 600);
        if (slots[k]) {
            if (op == 0) { void* m = t_realloc(slots[k], size); if (m || !size) slots[k] = m; }
            else { t_free(slots[k]); slots[k] = 0; }
        } else if (op == 1) slots[k] = t_calloc(1, size);
        else if (op == 2) slots[k] = (seed >> 3) % 5 == 0 ? t_memalign(BLOCK, BLOCK) : t_memalign(64 << (seed % 5), size);
        else if (op == 3) slots[k] = t_valloc(size);
        else slots[k] = t_malloc(size);
        if (depth) { printf("FAIL: lock held after call %d\n", i); return 1; }
        if (i % 1000 == 0) {
            struct wiiu_malloc_survey survey;
            wiiu_malloc_survey(&survey);
            if (survey.poolSlabs > mostSlabs)
                mostSlabs = survey.poolSlabs;
            size_t walked = t_mallinfo().uordblks, counted = wiiu_malloc_in_use();
            size_t diff = walked > counted ? walked - counted : counted - walked;
            if (diff) { printf("FAIL at call %d: mallinfo %zu, count %zu\n", i, walked, counted); return 1; }
            if (!counterFigures("random run"))
                return 1;
        }
    }
    for (int k = 0; k < 4096; k++) { t_free(slots[k]); slots[k] = 0; }
    if (wiiu_malloc_in_use() != t_mallinfo().uordblks || wiiu_malloc_heap_start() != arena) {
        printf("FAIL at the end: count %zu, mallinfo %zu\n", wiiu_malloc_in_use(), t_mallinfo().uordblks);
        return 1;
    }
    }
    if (!mostSlabs) {
        printf("FAIL: the random run never used the pool\n");
        return 1;
    }
    printf("all passed: the count matched mallinfo at every check, pool off and on (most slabs %zu)\n", mostSlabs);
    return 0;
}
