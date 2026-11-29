/*
 * Timing for malloc, free, realloc, calloc and memalign, for an app that links with
 * -Wl,--wrap=malloc,--wrap=free,--wrap=realloc,--wrap=calloc,--wrap=memalign. The linker then
 * sends every call to these, WebKit's, the C++ runtime's and wut's default heap alike, and each
 * one reads the time base around the real call. wiiu_malloc_window hands back the slowest of each
 * kind since the call before. wut's malloc lock keeps interrupts off on the calling core, and
 * other cores calling in spin with theirs off too, so a slow call is time no core gets back.
 *
 * Each core keeps its own figures, updated with interrupts off so a thread switch can't split an
 * update, and wiiu_malloc_window adds the three up as it clears them.
 */

#include <coreinit/core.h>
#include <coreinit/interrupts.h>
#include <coreinit/time.h>
#include <stddef.h>
#include <stdint.h>

#include "wiiucompat.h"

void* __real_malloc(size_t size);
void __real_free(void* block);
void* __real_realloc(void* block, size_t size);
void* __real_calloc(size_t count, size_t size);
void* __real_memalign(size_t alignment, size_t size);

struct core_figures {
    uint32_t calls;
    OSTick worst[WIIU_MALLOC_KINDS];
    uint32_t worst_bytes[WIIU_MALLOC_KINDS];
    uint32_t over_1ms[WIIU_MALLOC_KINDS];
};

static struct core_figures figures[3];
static OSTime windowStart;
static OSTick oneMs;

static void note(int kind, OSTick took, size_t bytes)
{
    if (!oneMs)
        oneMs = (OSTick)OSMillisecondsToTicks(1);
    BOOL enabled = OSDisableInterrupts();
    struct core_figures* core = &figures[OSGetCoreId() % 3];
    ++core->calls;
    if (took > core->worst[kind]) {
        core->worst[kind] = took;
        core->worst_bytes[kind] = (uint32_t)bytes;
    }
    if (took > oneMs)
        ++core->over_1ms[kind];
    OSRestoreInterrupts(enabled);
}

void* __wrap_malloc(size_t size)
{
    OSTick start = OSGetSystemTick();
    void* block = __real_malloc(size);
    note(WIIU_MALLOC, OSGetSystemTick() - start, size);
    return block;
}

void __wrap_free(void* block)
{
    OSTick start = OSGetSystemTick();
    __real_free(block);
    note(WIIU_FREE, OSGetSystemTick() - start, 0);
}

void* __wrap_realloc(void* block, size_t size)
{
    OSTick start = OSGetSystemTick();
    void* moved = __real_realloc(block, size);
    note(WIIU_REALLOC, OSGetSystemTick() - start, size);
    return moved;
}

void* __wrap_calloc(size_t count, size_t size)
{
    OSTick start = OSGetSystemTick();
    void* block = __real_calloc(count, size);
    note(WIIU_CALLOC, OSGetSystemTick() - start, count * size);
    return block;
}

void* __wrap_memalign(size_t alignment, size_t size)
{
    OSTick start = OSGetSystemTick();
    void* block = __real_memalign(alignment, size);
    note(WIIU_MEMALIGN, OSGetSystemTick() - start, size);
    return block;
}

void wiiu_malloc_window(struct wiiu_malloc_window* window)
{
    OSTime now = OSGetTime();
    window->window_ms = windowStart ? (uint32_t)OSTicksToMilliseconds(now - windowStart) : 0;
    windowStart = now;
    window->calls = 0;
    for (int kind = 0; kind < WIIU_MALLOC_KINDS; ++kind) {
        window->worst_us[kind] = 0;
        window->worst_bytes[kind] = 0;
        window->over_1ms[kind] = 0;
    }
    for (int index = 0; index < 3; ++index) {
        struct core_figures* core = &figures[index];
        // A call that lands between the read and the clear goes uncounted, which a window can
        // lose without changing what it says.
        window->calls += core->calls;
        core->calls = 0;
        for (int kind = 0; kind < WIIU_MALLOC_KINDS; ++kind) {
            uint32_t us = (uint32_t)OSTicksToMicroseconds(core->worst[kind]);
            if (us > window->worst_us[kind]) {
                window->worst_us[kind] = us;
                window->worst_bytes[kind] = core->worst_bytes[kind];
            }
            window->over_1ms[kind] += core->over_1ms[kind];
            core->worst[kind] = 0;
            core->worst_bytes[kind] = 0;
            core->over_1ms[kind] = 0;
        }
    }
}
