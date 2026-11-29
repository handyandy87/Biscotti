/*
 * What abort() does in an app linked with -Wl,--wrap=abort. Every RELEASE_ASSERT and CRASH() in
 * WebKit ends in abort(), and so does libstdc++'s terminate, but wut's abort only puts "Abort
 * called" on the screen. This puts the call stack in the system log and in log.txt first, through
 * the crash write that takes no lock and allocates nothing, since the abort can come from a failed
 * allocation. The addresses are where the loader put the RPX, and the __wrap_abort one lines them
 * up with the ELF.
 *
 * A program that defines its own __wrap_abort never pulls this file in.
 */

#ifdef __WIIU__

#include "wiiucompat.h"

#include <coreinit/debug.h>
#include <coreinit/thread.h>

#include <stdint.h>
#include <string.h>

extern void __real_abort(void) __attribute__((noreturn));

static size_t addHex(char* out, size_t at, size_t size, unsigned value)
{
    static const char digits[] = "0123456789abcdef";
    for (int shift = 28; shift >= 0 && at < size; shift -= 4)
        out[at++] = digits[(value >> shift) & 15];
    return at;
}

static size_t addText(char* out, size_t at, size_t size, const char* text)
{
    while (*text && at < size)
        out[at++] = *text++;
    return at;
}

void __wrap_abort(void)
{
    static char trace[2048];
    const char* app = wiiu_diag_app();
    unsigned from = (unsigned)(uintptr_t)__builtin_return_address(0);
    unsigned self = (unsigned)(uintptr_t)&__wrap_abort;
    OSReport("%s: abort called from %p, __wrap_abort at %p\n", app, (void*)(uintptr_t)from, (void*)(uintptr_t)self);

    size_t at = 0;
    const size_t size = sizeof(trace) - 1;
    at = addText(trace, at, size, "abort called from 0x");
    at = addHex(trace, at, size, from);
    at = addText(trace, at, size, ", __wrap_abort at 0x");
    at = addHex(trace, at, size, self);
    at = addText(trace, at, size, "\n");

    OSThread* thread = OSGetCurrentThread();
    uintptr_t low = (uintptr_t)thread->stackEnd;
    uintptr_t high = (uintptr_t)thread->stackStart;
    // A frame starts with the caller's stack pointer, and a function saves its return address one
    // word into its caller's frame.
    uintptr_t* frame = (uintptr_t*)__builtin_frame_address(0);
    for (unsigned depth = 0; depth < 64; ++depth) {
        uintptr_t next = frame[0];
        if (next <= (uintptr_t)frame || next < low || next + 8 > high)
            break;
        frame = (uintptr_t*)next;
        OSReport("%s:   from %08x\n", app, (unsigned)frame[1]);
        if (at + 16 < size) {
            at = addText(trace, at, size, "  from ");
            at = addHex(trace, at, size, (unsigned)frame[1]);
            at = addText(trace, at, size, "\n");
        }
    }
    wiiu_diag_crash(trace, at);
    __real_abort();
}

#endif
