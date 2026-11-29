// AUDIO_HOLD_TRACE: who holds a core's interrupts off. A 1 ms alarm on each watched core stamps a
// beat, and a sampler thread on another core notices when a beat stops while the hold is still
// on, and takes the stack of the thread running on the held core then. When the alarm comes back
// it records where the core came back and how long it was gone. Plain numbers and memory reads
// through a callback, so the Mac checks it.

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace Media::Audio::HoldTrace {

// Threshold when AUDIO_HOLD_TRACE=1. AX's frame is 3 ms, so a 4 ms hold can already cost one.
constexpr uint32_t kDefaultMillis = 4;
// Return addresses kept for each stack.
constexpr unsigned kCallers = 12;

// The threshold in microseconds for an AUDIO_HOLD_TRACE value, 0 for off: unset or 0 is off, 1 is
// kDefaultMillis, 2 to 100 is that many ms.
inline uint32_t thresholdMicros(const char* value)
{
    if (!value || !*value)
        return 0;
    int millis = atoi(value);
    if (millis <= 0)
        return 0;
    if (millis == 1)
        return kDefaultMillis * 1000;
    return static_cast<uint32_t>(millis > 100 ? 100 : millis) * 1000;
}

constexpr unsigned kAllCores = 7;

// The cores to watch for an AUDIO_HOLD_TRACE_CORES value, a bit a core: unset, empty or "all" is
// every core, "caller" the core AX starts on, and digits 0 to 2 in any order those cores. Anything
// else is every core, with note saying why.
inline unsigned watchedCores(const char* value, int caller, const char*& note)
{
    note = nullptr;
    if (!value || !*value || !strcmp(value, "all"))
        return kAllCores;
    if (!strcmp(value, "caller"))
        return caller >= 0 && caller <= 2 ? 1u << caller : kAllCores;
    unsigned cores = 0;
    for (const char* at = value; *at; ++at) {
        if (*at < '0' || *at > '2') {
            note = "isn't all, caller or digits 0 to 2, so every core";
            return kAllCores;
        }
        cores |= 1u << (*at - '0');
    }
    return cores;
}

// The beat the alarm keeps and the sampler watches. One alarm writes it, one sampler reads it;
// a torn read only costs one wrong guess about a hold.
class Beat {
public:
    // From the alarm, on every tick: returns how long since the last tick when that's over the
    // threshold, 0 otherwise. beat gets the count the hold ran under, which the sampler saw too.
    uint32_t tick(uint32_t now, uint32_t threshold, uint32_t& beat)
    {
        uint32_t gap = m_started ? now - m_last : 0;
        beat = m_count;
        m_last = now;
        m_count = m_count + 1;
        m_started = true;
        return gap > threshold ? gap : 0;
    }

    // From the sampler: true once for each hold while it's still on, with the count it's under and
    // how long it's been on so far.
    bool overdue(uint32_t now, uint32_t threshold, uint32_t& beat, uint32_t& sofar)
    {
        if (!m_started)
            return false;
        uint32_t count = m_count;
        uint32_t last = m_last;
        if (count == m_sampled || now - last <= threshold || now - last > 0x7fffffff)
            return false;
        m_sampled = count;
        beat = count;
        sofar = now - last;
        return true;
    }

private:
    volatile uint32_t m_last { 0 };
    volatile uint32_t m_count { 0 };
    volatile bool m_started { false };
    uint32_t m_sampled { 0xffffffff };
};

// Kept items, written by one thread and taken by another. An item written while the reader takes
// it can come out torn, which a trace can live with.
template<typename Item, size_t kKept>
class Ring {
public:
    void put(const Item& item)
    {
        m_items[m_written % kKept] = item;
        __atomic_thread_fence(__ATOMIC_RELEASE);
        m_written = m_written + 1;
    }

    // Calls each with what was written since the last take, oldest first, dropping past kKept.
    template<typename Each>
    void take(Each each)
    {
        uint32_t written = m_written;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        uint32_t from = written - m_read > kKept ? written - kKept : m_read;
        for (uint32_t index = from; index < written; ++index)
            each(m_items[index % kKept]);
        m_dropped += from - m_read;
        m_read = written;
    }

    uint32_t dropped() const { return m_dropped; }

private:
    Item m_items[kKept] { };
    volatile uint32_t m_written { 0 };
    uint32_t m_read { 0 };
    uint32_t m_dropped { 0 };
};

// A stack's bounds, low inclusive and high exclusive. All zero means any address read takes.
struct Bounds {
    uint32_t low { 0 };
    uint32_t high { 0 };
    bool holds(uint32_t address) const { return !high || (address >= low && address < high); }
};

// The return addresses on a PowerPC stack from sp, following the back chain: each frame's first
// word is the caller's sp, and the word after the caller's frame start is the return address its
// callee saved there. read gives a word, or false for an address it won't touch. Stops at a back
// chain of 0, which ends the stack, or at anything that doesn't go up.
template<typename Read>
unsigned walk(uint32_t sp, const Bounds& bounds, Read read, uint32_t* callers, unsigned most)
{
    unsigned count = 0;
    while (count < most) {
        uint32_t next = 0;
        uint32_t lr = 0;
        if (sp & 7 || !bounds.holds(sp) || !read(sp, next) || !next || next <= sp || next - sp > 0x10000
            || !bounds.holds(next) || !read(next + 4, lr))
            break;
        callers[count++] = lr;
        sp = next;
    }
    return count;
}

// Whether a back chain from sp goes up through at least two frames to the stack's top, a back
// chain of 0 or one past bounds, the way a whole stack does.
template<typename Read>
bool whole(uint32_t sp, const Bounds& bounds, Read read)
{
    unsigned frames = 0;
    for (unsigned step = 0; step < 512; ++step) {
        uint32_t next = 0;
        if (sp & 7 || !bounds.holds(sp) || !read(sp, next))
            return false;
        if (!next || (bounds.high && next >= bounds.high))
            return frames >= 2;
        if (next <= sp || next - sp > 0x10000)
            return false;
        sp = next;
        ++frames;
    }
    return false;
}

// For a thread that's running on another core, whose saved sp is stale: the lowest address from
// from up that starts a whole back chain, which is the deepest frame the stack shows. Frames
// below the live sp that their callers left behind can still chain up, so the first few found
// this way can be stale. 0 when nothing chains.
template<typename Read>
uint32_t deepest(uint32_t from, const Bounds& bounds, Read read)
{
    if (!bounds.high)
        return 0;
    uint32_t sp = (from < bounds.low ? bounds.low : from + 7) & ~7u;
    for (; sp + 8 <= bounds.high; sp += 8) {
        uint32_t next = 0;
        if (!read(sp, next) || next <= sp || next - sp > 0x10000 || next & 7)
            continue;
        if (whole(sp, bounds, read))
            return sp;
    }
    return 0;
}

// Where the alarm saw the core come back.
struct End {
    uint32_t beat { 0 };
    uint32_t micros { 0 };
    uint32_t thread { 0 };
    uint32_t name { 0 };
    uint32_t pc { 0 };
    uint32_t lr { 0 };
    uint32_t before { 0 };
    uint32_t beforeName { 0 };
    uint32_t count { 0 };
    uint32_t callers[kCallers] { };
};

// What ran on a core while a watched one was held, from the sampler.
struct Ran {
    uint32_t core { 0 };
    uint32_t thread { 0 };
    uint32_t name { 0 };
    uint32_t sp { 0 };
    uint32_t count { 0 };
    uint32_t callers[kCallers] { };
};

struct Seen {
    static constexpr unsigned kCores = 3;
    int held { 0 };
    uint32_t beat { 0 };
    uint32_t sofar { 0 };
    uint32_t count { 0 };
    Ran ran[kCores] { };
};

// Starts the trace when AUDIO_HOLD_TRACE asks for it: an alarm on each core AUDIO_HOLD_TRACE_CORES
// names, and a sampler on the core after next from the calling thread's, which logs the holds once
// a second. The sampler can't see a hold on its own core while it's on, so those only get the
// alarm's record. Once per process. Nothing on the Mac.
void start();
// Stops both. Only at the process's end.
void stop();

} // namespace Media::Audio::HoldTrace
