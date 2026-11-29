// The watchdog's back-chain walks in stackwalk.h on a fake PPC32 stack, on the Mac.
// usage: stackwalk-test

#include "stackwalk.h"

#include <cstdio>
#include <map>
#include <string>

using namespace browsertest;

static unsigned failures;

static void expect(bool condition, const std::string& what)
{
    if (!condition) {
        printf("FAIL %s\n", what.c_str());
        ++failures;
    }
}

int main()
{
    // A stack from 0x10000000 to 0x10001000 with three frames, and words anywhere else read as a
    // marker so a read outside it shows up.
    const uint32_t low = 0x10000000, high = 0x10001000;
    std::map<uint32_t, uint32_t> memory;
    uint32_t outside = 0;
    auto read = [&](uint32_t address) -> uint32_t {
        if (address < low || address > high - 4) {
            ++outside;
            return 0;
        }
        auto it = memory.find(address);
        return it == memory.end() ? 0 : it->second;
    };
    memory[0x10000800] = 0x10000900;
    memory[0x10000900] = 0x10000a00;
    memory[0x10000904] = 0x02001234;
    memory[0x10000a00] = 0x10000f00;
    memory[0x10000a04] = 0x02005678;
    memory[0x10000f04] = 0x02009abc;

    uint32_t returns[10];
    int count = walkChain(0x10000800, low, high, read, returns, 10);
    expect(count == 3 && returns[0] == 0x02001234 && returns[1] == 0x02005678 && returns[2] == 0x02009abc, "a good chain");

    // A back-chain word near the top of the address space: next + 8 wraps to 0 in 32 bits.
    expect(!frameInStack(0xfffffff8, low, high), "0xfffffff8 is not in the stack");
    expect(!frameInStack(0xfffffffc, low, high), "0xfffffffc is not in the stack");
    memory[0x10000a00] = 0xfffffff8;
    count = walkChain(0x10000800, low, high, read, returns, 10);
    expect(count == 2, "a chain stops at a link that wraps");

    // A stack that ends at the top of the address space still checks the right way.
    expect(frameInStack(0xfffffff0, 0xffff0000, 0xfffffff8), "a frame 8 below a high stack's top");
    expect(!frameInStack(0xfffffff8, 0xffff0000, 0xfffffff8), "a frame at a high stack's top");

    expect(!frameInStack(0x10000804, low, high), "an unaligned frame");
    expect(!frameInStack(high - 4, low, high), "a frame with no room for its return address");
    expect(!stackShapeOk(high, low), "a stack the wrong way round");
    expect(!stackShapeOk(low, low + 8), "a stack too small for a frame");
    expect(!stackShapeOk(low + 4, high), "an unaligned stack");

    // findLiveFrame only scans below a saved pointer that's a frame in the stack.
    memory[0x10000a00] = 0x10000f00;
    expect(findLiveFrame(0x10000a00, low, high, read) == 0x10000800, "the live frame below a saved pointer");
    expect(findLiveFrame(0xfffffff8, low, high, read) == 0, "a saved pointer near the top of memory");
    expect(findLiveFrame(0x20000000, low, high, read) == 0, "a saved pointer above the stack");
    expect(findLiveFrame(0x0ffffff8, low, high, read) == 0, "a saved pointer below the stack");

    expect(outside == 0, "no read outside the stack");
    if (failures)
        return 1;
    printf("stackwalk-test: ok\n");
    return 0;
}
