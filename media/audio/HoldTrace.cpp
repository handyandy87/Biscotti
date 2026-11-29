// The console side of HoldTrace.h.

#include "HoldTrace.h"

#ifdef __WIIU__

#include <coreinit/alarm.h>
#include <coreinit/context.h>
#include <coreinit/core.h>
#include <coreinit/debug.h>
#include <coreinit/memorymap.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <malloc.h>

#include <cstdio>
#include <cstring>

namespace Media::Audio::HoldTrace {

namespace {

constexpr uint32_t kTickMicros = 1000;
constexpr uint32_t kSampleMicros = 500;
constexpr uint32_t kReportMicros = 1000000;
constexpr uint32_t kSamplerStack = 16 * 1024;
// How far below a running thread's saved sp the sampler starts looking for its live frames.
constexpr uint32_t kScanBelow = 0x4000;

uint32_t threshold = 0;
// What each core's alarm keeps. Only that core's alarm writes it.
struct Watch {
    bool on { false };
    Beat beat;
    Ring<End, 16> ends;
    OSAlarm alarm;
    bool alarmSet { false };
    uint32_t lastContext { 0 };
};
Watch watches[Seen::kCores];
int samplerCore = -1;
Ring<Seen, 16> seens;
OSThread* sampler = nullptr;
uint8_t* samplerStack = nullptr;
volatile bool stopping = false;
char module[32] = "";

uint32_t now()
{
    return static_cast<uint32_t>(OSTicksToMicroseconds(OSGetSystemTime()));
}

// MEM2 holds the app's heap, stacks and threads. Anything else gets asked about first.
bool readable(uint32_t address, uint32_t size)
{
    if (address >= 0x10000000 && address <= 0x50000000 - size)
        return true;
    return address >= 0x01000000 && OSIsAddressValid(address) && OSIsAddressValid(address + size - 1);
}

bool read(uint32_t address, uint32_t& word)
{
    if (address & 3 || !readable(address, 4))
        return false;
    word = *reinterpret_cast<const volatile uint32_t*>(address);
    return true;
}

// The thread a context belongs to, 0 when it isn't a thread's: a thread's context is its first
// field, and both carry tags.
OSThread* threadOf(uint32_t context)
{
    if (!context || context & 7 || !readable(context, sizeof(OSThread)))
        return nullptr;
    auto* thread = reinterpret_cast<OSThread*>(context);
    if (thread->context.tag != OS_CONTEXT_TAG || thread->tag != OS_THREAD_TAG)
        return nullptr;
    return thread;
}

Bounds stackOf(const OSThread* thread)
{
    uint32_t start = reinterpret_cast<uint32_t>(thread->stackStart);
    uint32_t end = reinterpret_cast<uint32_t>(thread->stackEnd);
    uint32_t low = start < end ? start : end;
    uint32_t high = start < end ? end : start;
    if (!low || high - low > 0x1000000 || !readable(low, high - low))
        return { 0x10000000, 0x50000000 };
    return { low, high };
}

auto reader = [](uint32_t address, uint32_t& word) { return read(address, word); };

void tick(OSAlarm* alarm, OSContext* context)
{
    Watch* watch = nullptr;
    for (auto& each : watches) {
        if (&each.alarm == alarm)
            watch = &each;
    }
    if (!watch)
        return;
    uint32_t held = 0;
    uint32_t gap = watch->beat.tick(now(), threshold, held);
    uint32_t address = reinterpret_cast<uint32_t>(context);
    if (gap) {
        End end;
        end.beat = held;
        end.micros = gap;
        if (OSThread* thread = threadOf(address)) {
            end.thread = address;
            end.name = reinterpret_cast<uint32_t>(thread->name);
            end.pc = context->srr0;
            end.lr = context->lr;
            end.count = walk(context->gpr[1], stackOf(thread), reader, end.callers, kCallers);
        } else if (address && !(address & 7) && readable(address, sizeof(OSContext))) {
            end.pc = context->srr0;
            end.lr = context->lr;
        }
        if (OSThread* before = threadOf(watch->lastContext)) {
            end.before = watch->lastContext;
            end.beforeName = reinterpret_cast<uint32_t>(before->name);
        }
        watch->ends.put(end);
    }
    watch->lastContext = address;
}

// The running threads on the other cores, and the deepest stack each shows. Takes no lock and
// allocates nothing, since the holder may be holding the malloc lock.
Seen look()
{
    Seen seen;
    OSThread* self = OSGetCurrentThread();
    OSThread* first = self;
    for (unsigned step = 0; step < 512; ++step) {
        OSThread* prev = first->activeLink.prev;
        if (!prev || !threadOf(reinterpret_cast<uint32_t>(prev)))
            break;
        first = prev;
    }
    unsigned step = 0;
    for (OSThread* thread = first; thread && step < 512 && seen.count < Seen::kCores; ++step) {
        if (thread != self && thread->state & OS_THREAD_STATE_RUNNING) {
            Ran& ran = seen.ran[seen.count++];
            ran.core = thread->context.upir;
            ran.thread = reinterpret_cast<uint32_t>(thread);
            ran.name = reinterpret_cast<uint32_t>(thread->name);
            Bounds bounds = stackOf(thread);
            uint32_t saved = thread->context.gpr[1];
            uint32_t from = bounds.holds(saved) && saved > bounds.low + kScanBelow ? saved - kScanBelow : bounds.low;
            ran.sp = deepest(from, bounds, reader);
            if (ran.sp)
                ran.count = walk(ran.sp, bounds, reader, ran.callers, kCallers);
        }
        OSThread* next = thread->activeLink.next;
        thread = threadOf(reinterpret_cast<uint32_t>(next)) ? next : nullptr;
    }
    return seen;
}

// A thread's name in quotes, from memory that may be gone by now.
const char* nameOf(uint32_t thread, uint32_t name, char* out, size_t size)
{
    if (!thread) {
        snprintf(out, size, "no thread");
        return out;
    }
    size_t length = 0;
    out[length++] = '"';
    for (uint32_t at = name; at && length + 2 < size; ++at) {
        uint32_t word = 0;
        if (!read(at & ~3u, word))
            break;
        char c = static_cast<char>(word >> (24 - 8 * (at & 3)));
        if (!c)
            break;
        out[length++] = c >= ' ' && c < 127 ? c : '?';
    }
    out[length++] = '"';
    out[length] = 0;
    return out;
}

const char* addressesOf(const uint32_t* callers, uint32_t count, char* out, size_t size)
{
    size_t length = 0;
    out[0] = 0;
    for (uint32_t index = 0; index < count && length + 12 < size; ++index)
        length += snprintf(out + length, size - length, " 0x%08x", static_cast<unsigned>(callers[index]));
    if (!count)
        snprintf(out, size, " none");
    return out;
}

// Cafe OS's names for system and Aroma code, each address once a run.
uint32_t named[128];
unsigned namedCount = 0;

void name(uint32_t address)
{
    if (!address || namedCount >= sizeof(named) / sizeof(named[0]))
        return;
    for (unsigned index = 0; index < namedCount; ++index) {
        if (named[index] == address)
            return;
    }
    named[namedCount++] = address;
    char symbol[96] = "";
    OSGetSymbolName(address, symbol, sizeof(symbol));
    if (!symbol[0] || (module[0] && !strncmp(symbol, module, strlen(module))))
        return;
    OSReport("audio: hold names: 0x%08x %s\n", static_cast<unsigned>(address), symbol);
}

void report()
{
    Seen taken[16];
    unsigned seenCount = 0;
    seens.take([&](const Seen& seen) { taken[seenCount++] = seen; });
    char who[40];
    char before[40];
    char stack[kCallers * 11 + 8];
    uint32_t dropped = seens.dropped();
    for (unsigned core = 0; core < Seen::kCores; ++core) {
        Watch& watch = watches[core];
        if (!watch.on)
            continue;
        dropped += watch.ends.dropped();
        watch.ends.take([&](const End& end) {
            OSReport("audio: hold %u: core %u held %u.%u ms, came back in %s (0x%08x) at 0x%08x lr 0x%08x, callers%s; before it %s\n",
                static_cast<unsigned>(end.beat), core, static_cast<unsigned>(end.micros / 1000), static_cast<unsigned>(end.micros / 100 % 10),
                nameOf(end.thread, end.name, who, sizeof(who)), static_cast<unsigned>(end.thread), static_cast<unsigned>(end.pc),
                static_cast<unsigned>(end.lr), addressesOf(end.callers, end.count, stack, sizeof(stack)),
                nameOf(end.before, end.beforeName, before, sizeof(before)));
            name(end.pc);
            name(end.lr);
            for (uint32_t index = 0; index < end.count; ++index)
                name(end.callers[index]);
        });
    }
    for (unsigned index = 0; index < seenCount; ++index) {
        const Seen& seen = taken[index];
        if (!seen.count)
            OSReport("audio: hold %u: core %d held, %u ms in, no other thread was running\n", static_cast<unsigned>(seen.beat),
                seen.held, static_cast<unsigned>(seen.sofar / 1000));
        for (uint32_t at = 0; at < seen.count; ++at) {
            const Ran& ran = seen.ran[at];
            OSReport("audio: hold %u: core %d held, %u ms in, core %u ran %s (0x%08x), deepest frame 0x%08x, callers%s\n",
                static_cast<unsigned>(seen.beat), seen.held, static_cast<unsigned>(seen.sofar / 1000), static_cast<unsigned>(ran.core),
                nameOf(ran.thread, ran.name, who, sizeof(who)), static_cast<unsigned>(ran.thread), static_cast<unsigned>(ran.sp),
                addressesOf(ran.callers, ran.count, stack, sizeof(stack)));
            for (uint32_t index = 0; index < ran.count; ++index)
                name(ran.callers[index]);
        }
    }
    static uint32_t droppedSaid = 0;
    if (dropped != droppedSaid) {
        droppedSaid = dropped;
        OSReport("audio: hold trace dropped %u records so far\n", static_cast<unsigned>(dropped));
    }
}

int sample(int, const char**)
{
    uint32_t reported = now();
    while (!stopping) {
        OSSleepTicks(OSMicrosecondsToTicks(kSampleMicros));
        for (unsigned core = 0; core < Seen::kCores; ++core) {
            uint32_t held = 0;
            uint32_t sofar = 0;
            if (!watches[core].on || static_cast<int>(core) == samplerCore || !watches[core].beat.overdue(now(), threshold, held, sofar))
                continue;
            Seen seen = look();
            seen.held = static_cast<int>(core);
            seen.beat = held;
            seen.sofar = sofar;
            seens.put(seen);
        }
        if (now() - reported >= kReportMicros) {
            reported = now();
            report();
        }
    }
    report();
    return 0;
}

// Sets the periodic alarm of the core it runs on.
int arm(int, const char**)
{
    Watch& watch = watches[OSGetCoreId()];
    OSTime interval = OSMicrosecondsToTicks(kTickMicros);
    watch.alarmSet = OSSetPeriodicAlarm(&watch.alarm, OSGetTime() + interval, interval, tick);
    return 0;
}

} // namespace

void start()
{
    static bool tried = false;
    if (tried)
        return;
    tried = true;
    threshold = thresholdMicros(getenv("AUDIO_HOLD_TRACE"));
    if (!threshold)
        return;
    int caller = static_cast<int>(OSGetCoreId());
    const char* note = nullptr;
    const char* coresValue = getenv("AUDIO_HOLD_TRACE_CORES");
    unsigned cores = watchedCores(coresValue, caller, note);
    if (note)
        OSReport("audio: AUDIO_HOLD_TRACE_CORES=%s %s\n", coresValue, note);
    char symbol[96] = "";
    OSGetSymbolName(reinterpret_cast<uint32_t>(&tick), symbol, sizeof(symbol));
    if (const char* bar = strchr(symbol, '|'); bar && static_cast<size_t>(bar - symbol) < sizeof(module))
        snprintf(module, sizeof(module), "%.*s", static_cast<int>(bar - symbol), symbol);
    static const OSThreadAttributes affinity[] = { OS_THREAD_ATTRIB_AFFINITY_CPU0, OS_THREAD_ATTRIB_AFFINITY_CPU1,
        OS_THREAD_ATTRIB_AFFINITY_CPU2 };
    samplerCore = (caller + 2) % 3;
    samplerStack = static_cast<uint8_t*>(memalign(16, kSamplerStack));
    sampler = static_cast<OSThread*>(memalign(16, sizeof(OSThread)));
    for (unsigned core = 0; core < Seen::kCores; ++core) {
        if (!(cores & 1u << core))
            continue;
        Watch& watch = watches[core];
        watch.on = true;
        OSCreateAlarmEx(&watch.alarm, "hold trace");
        if (static_cast<int>(core) == caller) {
            arm(0, nullptr);
        } else if (sampler && samplerStack
            && OSCreateThread(sampler, arm, static_cast<int>(core), nullptr, samplerStack + kSamplerStack, kSamplerStack, 0,
                affinity[core])) {
            // An alarm goes on the alarm queue of the core that sets it, so a thread there sets it.
            OSResumeThread(sampler);
            OSJoinThread(sampler, nullptr);
        }
    }
    bool running = samplerStack && sampler
        && OSCreateThread(sampler, sample, 0, nullptr, samplerStack + kSamplerStack, kSamplerStack, 0, affinity[samplerCore]);
    if (running) {
        OSSetThreadName(sampler, "hold trace");
        OSResumeThread(sampler);
    } else {
        free(sampler);
        free(samplerStack);
        sampler = nullptr;
        samplerStack = nullptr;
    }
    for (unsigned core = 0; core < Seen::kCores; ++core) {
        if (!watches[core].on)
            continue;
        OSReport("audio: hold trace on core %u, holds over %u ms, alarm %s, sampler on core %d%s%s, tick at 0x%08x in %s\n", core,
            static_cast<unsigned>(threshold / 1000), watches[core].alarmSet ? "set" : "not set", samplerCore,
            running ? "" : " didn't start", static_cast<int>(core) == samplerCore ? " (its own, so no samples)" : "",
            static_cast<unsigned>(reinterpret_cast<uint32_t>(&tick)), module[0] ? module : "no module name");
    }
}

void stop()
{
    for (auto& watch : watches) {
        if (watch.alarmSet) {
            OSCancelAlarm(&watch.alarm);
            watch.alarmSet = false;
        }
    }
    if (sampler) {
        stopping = true;
        OSJoinThread(sampler, nullptr);
        free(sampler);
        free(samplerStack);
        sampler = nullptr;
        samplerStack = nullptr;
    }
}

} // namespace Media::Audio::HoldTrace

#else

namespace Media::Audio::HoldTrace {

void start() { }
void stop() { }

} // namespace Media::Audio::HoldTrace

#endif
