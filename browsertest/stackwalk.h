#pragma once

#include <cstdint>

// Back-chain walks over a PPC32 stack for the watchdog. Addresses are 32 bits, so every bound is
// written as a subtraction from high: frame + 8 wraps for a frame near the top of the address space.
// read(address) returns the word at address and is only called on addresses that pass frameInStack.

namespace browsertest {

// Whether low to high can hold frames at all: 8-byte aligned, the right way round, 16 bytes or more.
// Whether it's mapped is the caller's to check.
inline bool stackShapeOk(uint32_t low, uint32_t high)
{
    return low && !(low & 7) && high > low && high - low >= 16;
}

// Whether frame is 8-byte aligned and inside low to high with room for the return address one word
// in. low and high have to pass stackShapeOk.
inline bool frameInStack(uint32_t frame, uint32_t low, uint32_t high)
{
    return frame >= low && frame <= high - 8 && !(frame & 7);
}

// Fills returns with up to max return addresses from the chain starting at frame. Each link has to
// be above the one before and pass frameInStack, or the walk stops there.
template<typename Read>
int walkChain(uint32_t frame, uint32_t low, uint32_t high, Read read, uint32_t* returns, int max)
{
    int count = 0;
    while (count < max && frameInStack(frame, low, high)) {
        uint32_t next = read(frame);
        if (next <= frame || !frameInStack(next, low, high))
            break;
        returns[count++] = read(next + 4);
        frame = next;
    }
    return count;
}

// A running thread's saved stack pointer is from its last switch, and the frames it has made since
// sit below it. This finds the lowest spot below it whose chain of frames climbs back up to it;
// frames left over from calls that already returned can look the same, so it's a guess. Returns 0
// when saved isn't a frame in low to high or nothing climbs to it.
template<typename Read>
uint32_t findLiveFrame(uint32_t saved, uint32_t low, uint32_t high, Read read)
{
    if (!frameInStack(saved, low, high))
        return 0;
    uint32_t from = saved - low > 32 * 1024 ? saved - 32 * 1024 : low;
    for (uint32_t candidate = from; candidate < saved; candidate += 8) {
        uint32_t frame = candidate;
        for (int hops = 0; hops < 64 && frame < saved; ++hops) {
            uint32_t next = read(frame);
            if (next <= frame || next > saved || (next & 7))
                break;
            frame = next;
        }
        if (frame == saved)
            return candidate;
    }
    return 0;
}

}
