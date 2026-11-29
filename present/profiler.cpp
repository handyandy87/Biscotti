// The profiler in profiler.h. The file it writes is big-endian 32-bit words:
//
//   header   'WPRF', version, ticks per second, ticks between samples, the address profilerTick ran
//            at, the followed thread, then how many sample words, samples, samples dropped for
//            want of room, spans, strings, threads, modules and symbols follow
//   samples  ticks since start, the context the alarm interrupted, the step's address, the
//            followed thread's PC and LR, flags in the top half and the count of return addresses
//            in the bottom, the interrupted context's PC when it wasn't the followed thread's, then
//            the followed thread's return addresses, innermost first
//   spans    label's address, number, start, end
//   strings  address, length, then the bytes, padded to a word
//   threads  address, low and high end of its stack, name's address
//   modules  where the loader put each module's code and how long it is, then its name the way
//            strings have it, less the address
//   symbols  a code address outside webtest, then what Cafe OS calls it, the same way
//
// webtest/profile.py reads it.

#include "profiler.h"

#include "CardFile.h"

#include <coreinit/alarm.h>
#include <coreinit/context.h>
#include <coreinit/debug.h>
#include <coreinit/dynload.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <vector>

namespace {

constexpr uint32_t kMagic = 0x57505246;
constexpr uint32_t kVersion = 2;
constexpr uint32_t kSampleWords = 7;
constexpr uint32_t kMaxDepth = 160;

// Each sample's flags: the followed thread was the one the alarm interrupted, its saved stack
// pointer was inside its stack, the chain went on past kMaxDepth, and the chain ended on a link
// that wasn't a usable frame. Bits 8-15 have its OSThread state.
constexpr uint32_t kRunning = 1;
constexpr uint32_t kWalked = 2;
constexpr uint32_t kTruncated = 4;
constexpr uint32_t kBadLink = 8;

OSAlarm sampleAlarm;
uint32_t* buffer;
uint32_t capacity;
volatile uint32_t used;
volatile uint32_t samples;
volatile uint32_t dropped;
volatile uint32_t badLinks;
volatile bool sampling;
OSTime startTime;
const char* const volatile* currentStep;
OSThread* followed;
uintptr_t stackLow;
uintptr_t stackHigh;

struct Span {
    const char* label;
    uint32_t number;
    uint32_t start;
    uint32_t end;
};
std::vector<Span> spans;

// Where an app's threads, their stacks and their contexts can be: its own data and heaps with
// coreinit's, and Aroma's plugins. A fault in the alarm callback takes the console down, so a
// context anywhere else doesn't get read.
bool readable(uintptr_t address, uint32_t size)
{
    return (address >= 0x10000000 && address + size <= 0x50000000) || (address >= 0x80000000 && address + size <= 0x90000000);
}

// A frame this walk can read: a word-aligned address with its link and the word after it inside
// the followed thread's stack. Written so an address near the top of memory can't wrap past it.
bool usableFrame(uintptr_t address)
{
    return !(address & 3) && address >= stackLow && address <= stackHigh - 8;
}

} // namespace

// Runs on the alarm thread for the core. The followed thread only runs on this core and the alarm
// thread outranks it, so it stays switched out until this returns, with the registers it was
// interrupted or went to wait with in its OSContext.
extern "C" void profilerTick(OSAlarm*, OSContext* context)
{
    if (!sampling)
        return;
    uint32_t at = used;
    if (capacity - at < kSampleWords + kMaxDepth) {
        dropped = dropped + 1;
        return;
    }
    uint32_t* sample = buffer + at;
    const OSContext& saved = followed->context;
    bool running = context == &saved;
    uint32_t flags = (running ? kRunning : 0) | static_cast<uint32_t>(followed->state) << 8;
    uint32_t depth = 0;
    uintptr_t frame = saved.gpr[1];
    if (usableFrame(frame)) {
        flags |= kWalked;
        // A frame starts with the caller's stack pointer, and a function saves its return
        // address one word into its caller's frame. Compiled JavaScript leaves frames whose
        // first word is anything, and a sample in a prologue or epilogue has r1 and the chain
        // disagreeing, so a link is read only once it's a word inside the stack, past the frame
        // before it. A link of 0 is the chain's end. Any other that fails ends the walk.
        while (depth < kMaxDepth) {
            uintptr_t next = *reinterpret_cast<const uint32_t*>(frame);
            if (!next)
                break;
            if (next <= frame || !usableFrame(next)) {
                flags |= kBadLink;
                badLinks = badLinks + 1;
                break;
            }
            sample[kSampleWords + depth++] = reinterpret_cast<const uint32_t*>(next)[1];
            frame = next;
        }
        if (depth == kMaxDepth)
            flags |= kTruncated;
    }
    // What ran in its place, a thread or the idle loop.
    auto interrupted = reinterpret_cast<uintptr_t>(context);
    uint32_t other = 0;
    if (!running && !(interrupted & 7) && readable(interrupted, sizeof(OSContext)))
        other = context->srr0;
    sample[0] = static_cast<uint32_t>(OSGetSystemTime() - startTime);
    sample[1] = interrupted;
    sample[2] = reinterpret_cast<uintptr_t>(*currentStep);
    sample[3] = saved.srr0;
    sample[4] = saved.lr;
    sample[5] = flags << 16 | depth;
    sample[6] = other;
    used = at + kSampleWords + depth;
    samples = samples + 1;
}

namespace Profiler {

bool start(uint32_t intervalMicroseconds, uint32_t bufferBytes, const char* const volatile* step)
{
    buffer = static_cast<uint32_t*>(memalign(64, bufferBytes));
    if (!buffer)
        return false;
    capacity = bufferBytes / 4;
    used = 0;
    samples = 0;
    dropped = 0;
    badLinks = 0;
    currentStep = step;
    followed = OSGetCurrentThread();
    stackLow = reinterpret_cast<uintptr_t>(followed->stackEnd);
    stackHigh = reinterpret_cast<uintptr_t>(followed->stackStart);
    spans.clear();
    spans.reserve(256);
    startTime = OSGetSystemTime();
    sampling = true;
    OSCreateAlarmEx(&sampleAlarm, "profiler");
    // An alarm goes off on the core that set it.
    OSTime interval = OSMicrosecondsToTicks(intervalMicroseconds);
    OSSetPeriodicAlarm(&sampleAlarm, OSGetTime() + interval, interval, profilerTick);
    return true;
}

uint32_t now()
{
    return static_cast<uint32_t>(OSGetSystemTime() - startTime);
}

void mark(const char* label, uint32_t number, uint32_t start, uint32_t end)
{
    if (buffer)
        spans.push_back({ label, number, start, end });
}

void stop()
{
    sampling = false;
    OSCancelAlarm(&sampleAlarm);
}

namespace {

struct Thread {
    uint32_t address;
    uint32_t low;
    uint32_t high;
    uint32_t name;
};

struct Module {
    uint32_t text;
    uint32_t size;
    std::string name;
};

struct Symbol {
    uint32_t address;
    std::string name;
};

// What the loader has placed, when it says. Retail Cafe OS says nothing below a raised security
// level; Aroma raises it.
std::vector<Module> loadedModules()
{
    std::vector<Module> modules;
    int32_t count = OSDynLoad_GetNumberOfRPLs();
    if (count <= 0)
        return modules;
    std::vector<OSDynLoad_NotifyData> infos(count);
    if (!OSDynLoad_GetRPLInfo(0, count, infos.data()))
        return modules;
    for (auto& info : infos)
        modules.push_back({ info.textAddr, info.textSize, info.name ? info.name : "" });
    return modules;
}

// A NUL-terminated string in memory that can be read, cut at 96 bytes.
std::string readString(uint32_t address)
{
    std::string text;
    for (uint32_t offset = 0; offset < 96 && readable(address + offset, 1); ++offset) {
        char character = *reinterpret_cast<const char*>(address + offset);
        if (!character)
            break;
        text += character;
    }
    return text;
}

} // namespace

bool write(const std::string& path, std::string& summary)
{
    OSTime begin = OSGetSystemTime();
    auto sorted = [](std::vector<uint32_t>& values) {
        std::sort(values.begin(), values.end());
        values.erase(std::unique(values.begin(), values.end()), values.end());
    };
    std::vector<uint32_t> contexts;
    std::vector<uint32_t> strings;
    std::vector<uint32_t> code;
    for (uint32_t at = 0; at < used; at += kSampleWords + (buffer[at + 5] & 0xffff)) {
        contexts.push_back(buffer[at + 1]);
        if (buffer[at + 2])
            strings.push_back(buffer[at + 2]);
        // A return address stands for the call just before it, which is where profile.py looks
        // LR and the chain up.
        code.push_back(buffer[at + 3]);
        code.push_back(buffer[at + 4] - 4);
        code.push_back(buffer[at + 6]);
        for (uint32_t index = 0; index < (buffer[at + 5] & 0xffff); ++index)
            code.push_back(buffer[at + kSampleWords + index] - 4);
    }
    contexts.push_back(reinterpret_cast<uintptr_t>(followed));
    sorted(contexts);
    sorted(code);
    for (auto& span : spans)
        strings.push_back(reinterpret_cast<uintptr_t>(span.label));

    // The Mac names webtest's own code from the ELF. The rest of the code, the system's libraries'
    // from 0x01000000 and Aroma's plugins' from 0x80000000, gets Cafe OS's name for it, which for
    // webtest would only be a section and an offset. Without the loader's list there's no telling
    // webtest's code apart, so nothing gets named.
    auto modules = loadedModules();
    auto anchor = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&profilerTick));
    uint32_t ownText = 0;
    uint32_t ownSize = 0;
    for (auto& module : modules) {
        if (anchor - module.text < module.size) {
            ownText = module.text;
            ownSize = module.size;
        }
    }
    std::vector<Symbol> symbols;
    for (uint32_t address : code) {
        bool system = (address >= 0x01000000 && address < 0x10000000) || (address >= 0x80000000 && address < 0x90000000);
        if (!ownSize || !system || address - ownText < ownSize)
            continue;
        char name[128] = { };
        OSGetSymbolName(address, name, sizeof(name));
        if (name[0])
            symbols.push_back({ address, name });
    }

    // Only the threads the samples caught. One that has ended since may have had its memory taken
    // for something else, so its name can come out wrong, but it still reads as memory.
    std::vector<Thread> threads;
    for (uint32_t context : contexts) {
        if ((context & 7) || !readable(context, sizeof(OSThread)))
            continue;
        auto* thread = reinterpret_cast<const OSThread*>(context);
        if (thread->tag != OS_THREAD_TAG)
            continue;
        auto name = reinterpret_cast<uintptr_t>(thread->name);
        threads.push_back({ context, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(thread->stackEnd)),
            static_cast<uint32_t>(reinterpret_cast<uintptr_t>(thread->stackStart)), static_cast<uint32_t>(name) });
        if (name)
            strings.push_back(name);
    }
    sorted(strings);

    int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) {
        summary = "profile: can't write " + path;
        return false;
    }
    // Aligned, so each flush of it goes to FSA in one call. Without it each piece is its own write.
    constexpr size_t kFileBuffer = 64 * 1024;
    auto* fileBuffer = static_cast<char*>(memalign(0x40, kFileBuffer));
    size_t held = 0;
    bool written = true;
    auto put = [&](const void* data, size_t size) {
        auto* at = static_cast<const char*>(data);
        if (!fileBuffer) {
            written = written && Present::writeAll(fd, at, size);
            return;
        }
        while (size && written) {
            size_t step = std::min(size, kFileBuffer - held);
            memcpy(fileBuffer + held, at, step);
            held += step;
            at += step;
            size -= step;
            if (held == kFileBuffer) {
                written = Present::writeAll(fd, fileBuffer, held);
                held = 0;
            }
        }
    };
    auto word = [&](uint32_t value) { put(&value, 4); };
    auto text = [&](std::string bytes) {
        word(bytes.size());
        bytes.resize((bytes.size() + 3) & ~3u, '\0');
        put(bytes.data(), bytes.size());
    };
    word(kMagic);
    word(kVersion);
    word(OSTimerClockSpeed);
    word(static_cast<uint32_t>(sampleAlarm.period));
    word(anchor);
    word(reinterpret_cast<uintptr_t>(followed));
    word(used);
    word(samples);
    word(dropped);
    word(spans.size());
    word(strings.size());
    word(threads.size());
    word(modules.size());
    word(symbols.size());
    put(buffer, static_cast<size_t>(used) * 4);
    for (auto& span : spans) {
        word(reinterpret_cast<uintptr_t>(span.label));
        word(span.number);
        word(span.start);
        word(span.end);
    }
    for (uint32_t address : strings) {
        word(address);
        text(readString(address));
    }
    for (auto& thread : threads) {
        word(thread.address);
        word(thread.low);
        word(thread.high);
        word(thread.name);
    }
    for (auto& module : modules) {
        word(module.text);
        word(module.size);
        text(module.name);
    }
    for (auto& symbol : symbols) {
        word(symbol.address);
        text(symbol.name);
    }
    if (held && written)
        written = Present::writeAll(fd, fileBuffer, held);
    written = ::close(fd) == 0 && written;
    free(fileBuffer);

    char line[224];
    snprintf(line, sizeof(line), "profile: %u samples, %u dropped, %u walks ended on a bad link, %u threads, %u modules, %u KiB %s in %u ms",
        static_cast<unsigned>(samples), static_cast<unsigned>(dropped), static_cast<unsigned>(badLinks), static_cast<unsigned>(threads.size()),
        static_cast<unsigned>(modules.size()), static_cast<unsigned>(used / 256), written ? "written" : "NOT written",
        static_cast<unsigned>(OSTicksToMilliseconds(OSGetSystemTime() - begin)));
    summary = line;
    free(buffer);
    buffer = nullptr;
    return written;
}

} // namespace Profiler
