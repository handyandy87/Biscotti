/*
 * What a DSI, ISI or program exception does in an app that calls wiiu_crash_context_start: the
 * faulting thread's registers and call stack go to the system log and to log.txt, and then the
 * screen says where the log is, through OSFatal.
 *
 * Cafe OS runs an exception callback where nothing that waits on the IOS can run, and the SD card
 * is behind the IOS. So the callback only copies the context and sends the thread on to crashMain,
 * on its own stack when that still has room and on a spare one when it doesn't, with interrupts on.
 * crashMain is then a plain function on that thread. It takes no lock and allocates nothing, since
 * the fault can come with the heap's lock held. A fault in crashMain, or on a second thread while
 * the first one is written, goes to Cafe OS's own handler.
 *
 * wiiu_crash_text builds on the Mac too, for the test in compat/test.
 */

#include "wiiucompat.h"

#include <stdint.h>
#include <string.h>

static size_t addText(char* out, size_t at, size_t size, const char* text)
{
    while (*text && at < size)
        out[at++] = *text++;
    return at;
}

static size_t addHex(char* out, size_t at, size_t size, uint32_t value)
{
    static const char digits[] = "0123456789abcdef";
    for (int shift = 28; shift >= 0 && at < size; shift -= 4)
        out[at++] = digits[(value >> shift) & 15];
    return at;
}

static size_t addNumber(char* out, size_t at, size_t size, unsigned value)
{
    char digits[12];
    size_t count = 0;
    do {
        digits[count++] = (char)('0' + value % 10);
        value /= 10;
    } while (value && count < sizeof(digits));
    while (count && at < size)
        out[at++] = digits[--count];
    return at;
}

static const char* kindOf(const struct wiiu_crash_info* info)
{
    switch (info->type) {
    case WIIU_CRASH_DSI:
        return "DSI (bad data address)";
    case WIIU_CRASH_ISI:
        return "ISI (bad instruction address)";
    default:
        // SRR1's program exception bits: 0x20000 a trap, 0x40000 privileged, 0x80000 illegal.
        if (info->msr & 0x20000)
            return "program exception (trap)";
        if (info->msr & 0x80000)
            return "program exception (illegal instruction)";
        if (info->msr & 0x40000)
            return "program exception (privileged instruction)";
        return "program exception";
    }
}

size_t wiiu_crash_text(char* out, size_t size, const struct wiiu_crash_info* info, wiiu_crash_read read, void* context)
{
    if (!size)
        return 0;
    const size_t end = size - 1;
    size_t at = 0;
    at = addText(out, at, end, kindOf(info));
    at = addText(out, at, end, " on thread ");
    at = addText(out, at, end, info->thread ? info->thread : "(no name)");
    at = addText(out, at, end, ", core ");
    at = addNumber(out, at, end, (unsigned)info->core);
    at = addText(out, at, end, ": pc 0x");
    at = addHex(out, at, end, info->pc);
    at = addText(out, at, end, ", lr 0x");
    at = addHex(out, at, end, info->lr);
    if (info->type == WIIU_CRASH_DSI) {
        at = addText(out, at, end, ", dar 0x");
        at = addHex(out, at, end, info->dar);
        at = addText(out, at, end, ", dsisr 0x");
        at = addHex(out, at, end, info->dsisr);
    }
    at = addText(out, at, end, ", sp 0x");
    at = addHex(out, at, end, info->gpr[1]);
    at = addText(out, at, end, ", msr 0x");
    at = addHex(out, at, end, info->msr);
    // MSR's EE bit: interrupts were on where it faulted.
    if (!(info->msr & 0x8000))
        at = addText(out, at, end, ", interrupts were off");
    at = addText(out, at, end, "\n");
    for (int row = 0; row < 4; ++row) {
        at = addText(out, at, end, row ? "  r" : "  r0 ");
        if (row)
            at = addNumber(out, at, end, (unsigned)row * 8);
        for (int column = 0; column < 8; ++column) {
            at = addText(out, at, end, " ");
            at = addHex(out, at, end, info->gpr[row * 8 + column]);
        }
        at = addText(out, at, end, "\n");
    }
    at = addText(out, at, end, "  ctr ");
    at = addHex(out, at, end, info->ctr);
    at = addText(out, at, end, ", cr ");
    at = addHex(out, at, end, info->cr);
    at = addText(out, at, end, ", xer ");
    at = addHex(out, at, end, info->xer);
    at = addText(out, at, end, "\n");

    // A frame starts with the caller's stack pointer, and a function saves its return address one
    // word into its caller's frame. A leaf function's caller is only in lr, above.
    uint32_t frame = info->gpr[1];
    unsigned depth = 0;
    for (; depth < WIIU_CRASH_FRAMES; ++depth) {
        uint32_t next = 0;
        uint32_t back = 0;
        if (frame & 3 || !read(frame, &next, context))
            break;
        if (next <= frame || next & 3 || next < info->stackLow || next + 8 > info->stackHigh)
            break;
        if (!read(next + 4, &back, context))
            break;
        frame = next;
        if (at + 18 >= end)
            break;
        at = addText(out, at, end, "  from ");
        at = addHex(out, at, end, back);
        at = addText(out, at, end, "\n");
    }
    if (!depth)
        at = addText(out, at, end, "  no stack to walk\n");
    out[at] = 0;
    return at;
}

#ifdef __WIIU__

#include <coreinit/context.h>
#include <coreinit/core.h>
#include <coreinit/debug.h>
#include <coreinit/exception.h>
#include <coreinit/memorymap.h>
#include <coreinit/thread.h>

#include <stdlib.h>

// The least a thread's own stack must have left below its stack pointer for crashMain to run on it.
#define OWN_STACK_ROOM (16 * 1024)
#define SPARE_STACK (32 * 1024)

static OSContext saved;
static int savedType;
// 0 armed, 1 a thread is being written, 2 done.
static volatile uint32_t state;
static __attribute__((aligned(16))) uint8_t spareStack[SPARE_STACK];
static char text[3072];

static int readWord(uint32_t address, uint32_t* value, void* context)
{
    (void)context;
    if (!OSIsAddressValid(address) || !OSIsAddressValid(address + 3))
        return 0;
    *value = *(volatile uint32_t*)(uintptr_t)address;
    return 1;
}

static void sayLines(const char* app, const char* from, size_t length)
{
    char line[160];
    size_t at = 0;
    for (size_t index = 0; index < length; ++index) {
        if (from[index] == '\n' || at == sizeof(line) - 1) {
            line[at] = 0;
            OSReport("%s: %s\n", app, line);
            at = 0;
            if (from[index] == '\n')
                continue;
        }
        line[at++] = from[index];
    }
}

static __attribute__((noreturn)) void crashMain(void)
{
    OSThread* thread = OSGetCurrentThread();
    struct wiiu_crash_info info;
    memset(&info, 0, sizeof(info));
    info.type = savedType;
    info.thread = thread->name && OSIsAddressValid((uint32_t)(uintptr_t)thread->name) ? thread->name : NULL;
    info.core = (int)OSGetCoreId();
    memcpy(info.gpr, saved.gpr, sizeof(info.gpr));
    info.pc = saved.srr0;
    info.lr = saved.lr;
    info.ctr = saved.ctr;
    info.cr = saved.cr;
    info.xer = saved.xer;
    info.msr = saved.srr1;
    info.dar = saved.dar;
    info.dsisr = saved.dsisr;
    info.stackLow = (uint32_t)(uintptr_t)thread->stackEnd;
    info.stackHigh = (uint32_t)(uintptr_t)thread->stackStart;
    size_t length = wiiu_crash_text(text, sizeof(text), &info, readWord, NULL);
    const char* app = wiiu_diag_app();
    sayLines(app, text, length);
    wiiu_diag_crash(text, length);
    state = 2;

    char fatal[256];
    size_t at = 0;
    const size_t end = sizeof(fatal) - 1;
    at = addText(fatal, at, end, app);
    at = addText(fatal, at, end, " crashed: ");
    at = addText(fatal, at, end, kindOf(&info));
    at = addText(fatal, at, end, " at 0x");
    at = addHex(fatal, at, end, info.pc);
    at = addText(fatal, at, end, ".\nThe details are in log.txt in its folder on the SD card.\n\nHold the POWER button to turn the console off.");
    fatal[at] = 0;
    OSFatal(fatal);
    for (;;)
        OSSleepTicks(OSMillisecondsToTicks(1000));
}

static BOOL caught(OSContext* context, int type)
{
    if (!__sync_bool_compare_and_swap(&state, 0, 1))
        return FALSE;
    memcpy(&saved, context, sizeof(saved));
    savedType = type;
    OSThread* thread = OSGetCurrentThread();
    uint32_t sp = context->gpr[1];
    uint32_t low = (uint32_t)(uintptr_t)thread->stackEnd;
    uint32_t high = (uint32_t)(uintptr_t)thread->stackStart;
    // Below the faulting frame on the thread's own stack when there's room, so nothing sees a stack
    // pointer outside the thread's stack; the spare one after an overflow or a stack pointer gone bad.
    uint32_t stack;
    if (sp > low + OWN_STACK_ROOM && sp <= high)
        stack = (sp - 1024) & ~15u;
    else
        stack = ((uint32_t)(uintptr_t)spareStack + SPARE_STACK - 64) & ~15u;
    *(uint32_t*)(uintptr_t)stack = 0;
    context->gpr[1] = stack;
    context->srr0 = (uint32_t)(uintptr_t)crashMain;
    context->lr = 0;
    // MSR's EE bit, so the SD card's requests can finish.
    context->srr1 |= 0x8000;
    return TRUE;
}

static BOOL caughtDsi(OSContext* context) { return caught(context, WIIU_CRASH_DSI); }
static BOOL caughtIsi(OSContext* context) { return caught(context, WIIU_CRASH_ISI); }
static BOOL caughtProgram(OSContext* context) { return caught(context, WIIU_CRASH_PROGRAM); }

int wiiu_crash_context_start(void)
{
    const char* value = getenv("CRASH_CONTEXT");
    if (value && !strcmp(value, "0")) {
        wiiu_diag_line(WIIU_LOG_INFO, "crash: CRASH_CONTEXT=0, a fault goes to Cafe OS's handler only");
        return 0;
    }
    static const struct {
        OSExceptionType type;
        OSExceptionCallbackFn callback;
        const char* name;
    } kinds[] = {
        { OS_EXCEPTION_TYPE_DSI, caughtDsi, "DSI" },
        { OS_EXCEPTION_TYPE_ISI, caughtIsi, "ISI" },
        { OS_EXCEPTION_TYPE_PROGRAM, caughtProgram, "program" },
    };
    int set = 0;
    for (size_t index = 0; index < sizeof(kinds) / sizeof(kinds[0]); ++index) {
        OSExceptionCallbackFn before = OSSetExceptionCallbackEx(OS_EXCEPTION_MODE_GLOBAL_ALL_CORES, kinds[index].type, kinds[index].callback);
        // Someone else's callback, a debugger's say, stays.
        if (before && before != kinds[index].callback) {
            OSSetExceptionCallbackEx(OS_EXCEPTION_MODE_GLOBAL_ALL_CORES, kinds[index].type, before);
            wiiu_diag_line(WIIU_LOG_WARN, "crash: a %s callback was already set, so it stays and that fault isn't written here", kinds[index].name);
            continue;
        }
        ++set;
    }
    wiiu_diag_line(WIIU_LOG_INFO, "crash: %d of 3 fault kinds (DSI, ISI, program) write the thread's registers and stack to log.txt", set);
    // A fault on purpose, to check the handler on the console: dsi, isi or trap.
    const char* test = getenv("CRASH_CONTEXT_TEST");
    if (test && *test && set) {
        // Through a volatile, so the compiler can't see the bad address and put a trap in its place.
        static volatile uintptr_t bad = 4;
        wiiu_diag_line(WIIU_LOG_WARN, "crash: CRASH_CONTEXT_TEST=%s, a fault on purpose", test);
        if (!strcmp(test, "dsi"))
            *(volatile uint32_t*)bad = 0;
        else if (!strcmp(test, "isi"))
            ((void (*)(void))bad)();
        else if (!strcmp(test, "trap"))
            __builtin_trap();
    }
    return set;
}

#endif
