// HoldTrace.h on the Mac: the AUDIO_HOLD_TRACE values, the beat the alarm keeps and the sampler
// watches, the kept records, and the stack walks over a made-up PowerPC stack, big-endian the
// way the console's memory is.

#include "audio/HoldTrace.h"

#include <cstdio>
#include <vector>

using namespace Media::Audio::HoldTrace;

namespace {

int failures = 0;

void expect(bool ok, const char* what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        ++failures;
    }
}

// A stack's memory as the console holds it: big-endian words from base up.
class Image {
public:
    Image(uint32_t base, uint32_t size)
        : m_base(base)
        , m_bytes(size, 0)
    {
    }

    void put(uint32_t address, uint32_t word)
    {
        uint32_t at = address - m_base;
        m_bytes[at] = static_cast<uint8_t>(word >> 24);
        m_bytes[at + 1] = static_cast<uint8_t>(word >> 16);
        m_bytes[at + 2] = static_cast<uint8_t>(word >> 8);
        m_bytes[at + 3] = static_cast<uint8_t>(word);
    }

    bool read(uint32_t address, uint32_t& word) const
    {
        ++reads;
        if (address & 3 || address < m_base || address - m_base + 4 > m_bytes.size())
            return false;
        uint32_t at = address - m_base;
        word = static_cast<uint32_t>(m_bytes[at]) << 24 | static_cast<uint32_t>(m_bytes[at + 1]) << 16
            | static_cast<uint32_t>(m_bytes[at + 2]) << 8 | m_bytes[at + 3];
        return true;
    }

    // A frame at sp whose caller's frame is at next, and the return address into that caller,
    // which the PowerPC EABI keeps in the word after the caller's back chain.
    void frame(uint32_t sp, uint32_t next, uint32_t returnTo)
    {
        put(sp, next);
        if (next)
            put(next + 4, returnTo);
    }

    mutable unsigned reads { 0 };

private:
    uint32_t m_base;
    std::vector<uint8_t> m_bytes;
};

void values()
{
    expect(thresholdMicros(nullptr) == 0, "unset is off");
    expect(thresholdMicros("") == 0, "empty is off");
    expect(thresholdMicros("0") == 0, "0 is off");
    expect(thresholdMicros("-3") == 0, "a negative is off");
    expect(thresholdMicros("1") == kDefaultMillis * 1000, "1 is the default threshold");
    expect(thresholdMicros("10") == 10000, "10 is 10 ms");
    expect(thresholdMicros("500") == 100000, "past 100 is 100 ms");

    const char* note = nullptr;
    expect(watchedCores(nullptr, 2, note) == kAllCores && !note, "unset watches every core");
    expect(watchedCores("", 2, note) == kAllCores && !note, "empty watches every core");
    expect(watchedCores("all", 2, note) == kAllCores && !note, "all watches every core");
    expect(watchedCores("caller", 2, note) == 4 && !note, "caller watches the core AX starts on");
    expect(watchedCores("caller", 0, note) == 1, "caller on core 0");
    expect(watchedCores("1", 2, note) == 2 && !note, "1 watches core 1 alone");
    expect(watchedCores("20", 1, note) == 5 && !note, "digits in any order");
    expect(watchedCores("012", 1, note) == kAllCores && !note, "all three digits");
    expect(watchedCores("3", 1, note) == kAllCores && note, "a core past 2 watches every core and says so");
    expect(watchedCores("0,2", 1, note) == kAllCores && note, "a comma isn't a digit");
}

void beats()
{
    constexpr uint32_t threshold = 4000;
    Beat beat;
    uint32_t held = 0;
    uint32_t sofar = 0;
    uint32_t now = 0xffff0000;
    expect(!beat.overdue(now + 10000, threshold, held, sofar), "nothing is overdue before the first tick");
    // On time, across the clock's wrap.
    for (int index = 0; index < 100; ++index, now += 1000)
        expect(!beat.tick(now, threshold, held), "a tick on time isn't a hold");
    uint32_t last = now - 1000;
    expect(!beat.overdue(last + 3000, threshold, held, sofar), "3 ms without a tick isn't overdue yet");
    expect(beat.overdue(last + 5000, threshold, held, sofar), "5 ms without a tick is overdue");
    uint32_t seenBeat = held;
    expect(sofar == 5000, "overdue says how long so far");
    expect(!beat.overdue(last + 6000, threshold, held, sofar), "one look for each hold");
    uint32_t endBeat = 0;
    expect(beat.tick(last + 20500, threshold, endBeat) == 20500, "the tick after a 20.5 ms hold says so");
    expect(endBeat == seenBeat, "the alarm and the sampler give the hold the same number");
    expect(!beat.tick(last + 21500, threshold, held), "back on time");
    expect(!beat.overdue(last + 22000, threshold, held, sofar), "nothing overdue once ticks come again");
    expect(beat.overdue(last + 26000, threshold, held, sofar) && held == endBeat + 2, "the next hold gets the next number");
}

void rings()
{
    Ring<End, 16> ring;
    for (uint32_t index = 0; index < 20; ++index) {
        End end;
        end.beat = index;
        ring.put(end);
    }
    std::vector<uint32_t> taken;
    ring.take([&](const End& end) { taken.push_back(end.beat); });
    expect(taken.size() == 16 && taken.front() == 4 && taken.back() == 19, "the newest 16 come out, oldest first");
    expect(ring.dropped() == 4, "the four past 16 count as dropped");
    taken.clear();
    ring.take([&](const End& end) { taken.push_back(end.beat); });
    expect(taken.empty(), "nothing twice");
}

// Four frames from deep to the top, the top one with a back chain of 0, the way a thread's
// first frame ends its stack.
constexpr uint32_t kBase = 0x1f900000;
constexpr uint32_t kSize = 0x10000;
constexpr uint32_t kFrames[] = { 0x1f90c000, 0x1f90c040, 0x1f90c0a0, 0x1f90c200, 0x1f90ff00 };
constexpr uint32_t kReturns[] = { 0x02345678, 0x0234a000, 0x0103d3a8, 0x02100010 };

Image stack()
{
    Image image(kBase, kSize);
    for (unsigned index = 0; index + 1 < sizeof(kFrames) / sizeof(kFrames[0]); ++index)
        image.frame(kFrames[index], kFrames[index + 1], kReturns[index]);
    image.frame(kFrames[4], 0, 0);
    // Words in the frames that only look like stack addresses: saved registers pointing at
    // buffers further up.
    image.put(0x1f90c010, 0x1f90c100);
    image.put(0x1f90c0b0, 0x1f90c0a4);
    return image;
}

void walks()
{
    Image image = stack();
    auto read = [&](uint32_t address, uint32_t& word) { return image.read(address, word); };
    Bounds bounds { kBase, kBase + kSize };
    uint32_t callers[kCallers] = { };
    unsigned count = walk(kFrames[0], bounds, read, callers, kCallers);
    expect(count == 4, "four return addresses up to the top frame");
    for (unsigned index = 0; index < 4 && index < count; ++index)
        expect(callers[index] == kReturns[index], "each frame's caller in order");
    expect(walk(kFrames[0], bounds, read, callers, 2) == 2 && callers[1] == kReturns[1], "stops at the most asked for");
    expect(walk(kFrames[0] + 4, bounds, read, callers, kCallers) == 0, "no walk from a misaligned sp");
    expect(walk(0x30000000, bounds, read, callers, kCallers) == 0, "no walk from outside the stack");
    expect(walk(kFrames[2], Bounds { kBase, kFrames[3] }, read, callers, kCallers) == 0,
        "stops where the chain leaves the stack");
    expect(walk(kFrames[0], Bounds { }, read, callers, kCallers) == 4, "no bounds leaves it to read");

    // A back chain that points down, as a word written over a frame would.
    Image looped = stack();
    looped.put(kFrames[2], kFrames[0]);
    auto readLooped = [&](uint32_t address, uint32_t& word) { return looped.read(address, word); };
    expect(walk(kFrames[0], bounds, readLooped, callers, kCallers) == 2, "stops where the chain goes down");
    expect(!whole(kFrames[0], bounds, readLooped), "a chain that goes down isn't a whole stack");

    expect(whole(kFrames[0], bounds, read), "the made-up stack is whole");
    expect(!whole(kFrames[3], bounds, read), "one frame alone isn't");
    expect(!whole(0x1f90c010, bounds, read), "a saved register isn't a frame");
}

void scans()
{
    Image image = stack();
    auto read = [&](uint32_t address, uint32_t& word) { return image.read(address, word); };
    Bounds bounds { kBase, kBase + kSize };
    image.reads = 0;
    expect(deepest(kBase, bounds, read) == kFrames[0], "the scan finds the deepest frame from the stack's bottom");
    expect(image.reads < kSize / 4 + 200, "the scan reads each word about once when nothing chains");
    expect(deepest(kFrames[0] - 0x4000, bounds, read) == kFrames[0], "and from below the saved sp");
    expect(deepest(kFrames[1], bounds, read) == kFrames[1], "from above the deepest frame it finds the next one up");
    expect(deepest(kBase, Bounds { }, read) == 0, "no scan without bounds");

    // A frame a call left behind below the live one, still chaining up into it.
    image.frame(0x1f90bf00, kFrames[0], 0x02999999);
    expect(deepest(kBase, bounds, read) == 0x1f90bf00, "a frame left behind that still chains comes first");
    uint32_t callers[kCallers] = { };
    unsigned count = walk(0x1f90bf00, bounds, read, callers, kCallers);
    expect(count == 5 && callers[0] == 0x02999999 && callers[1] == kReturns[0], "its walk carries the live callers after it");

    // A thread's stack that ends by stepping past the top, with no 0 back chain.
    Image open(kBase, kSize);
    open.frame(0x1f904000, 0x1f904100, 0x02000100);
    open.frame(0x1f904100, 0x1f904200, 0x02000200);
    open.put(0x1f904200, kBase + kSize + 0x10);
    auto readOpen = [&](uint32_t address, uint32_t& word) { return open.read(address, word); };
    expect(whole(0x1f904000, bounds, readOpen), "a chain that steps past the top is whole");
    expect(deepest(kBase, bounds, readOpen) == 0x1f904000, "and the scan takes it");
}

} // namespace

int main()
{
    values();
    beats();
    rings();
    walks();
    scans();
    if (failures) {
        printf("hold-trace-test: %d failed\n", failures);
        return 1;
    }
    printf("hold-trace-test: passed\n");
    return 0;
}
