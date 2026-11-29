// One allocation for every ring of an output, inside one 512 MiB block of physical memory, where AX
// needs a voice's samples: it keeps a single 3-bit page for the loop, end and current addresses.
// An allocation that crosses a block line is held aside while the next is tried, so the allocator
// can't hand the same one back, and freed once one fits. When none fits in kTries, the last one is
// used only if the line falls between two rings, since each voice reads one ring; otherwise there's
// no block. The allocator, free and the physical address come in as
// plain functions, so the Mac checks give their own.
//
// Internal.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace Media::Audio {

struct RingBlock {
    static constexpr uint32_t kBlockShift = 29;
    static constexpr unsigned kTries = 4;
    // The rings' alignment, a cache line, so each ring flushes on its own lines.
    static constexpr size_t kAlign = 0x40;

    using Allocate = void* (*)(size_t align, size_t bytes);
    using Release = void (*)(void*);
    using Physical = uint32_t (*)(uintptr_t effective);

    struct Taken {
        void* block { nullptr };
        // Allocations it took to get one in a block, and where the block starts in physical memory.
        unsigned tries { 0 };
        uint32_t physical { 0 };
        bool oneBlock { false };
        // With no block: whether allocations came back but every one put a ring across a line.
        bool crossed { false };
    };

    static bool sameBlock(uint32_t first, uint32_t last) { return first >> kBlockShift == last >> kBlockShift; }

    // Whether each ringBytes piece of bytes from at sits in one block.
    static bool ringsFit(uintptr_t at, size_t bytes, size_t ringBytes, Physical physical)
    {
        for (size_t offset = 0; offset < bytes; offset += ringBytes) {
            if (!sameBlock(physical(at + offset), physical(at + offset + ringBytes - 1)))
                return false;
        }
        return true;
    }

    // bytes for the rings, ringBytes each, a multiple of kAlign so they all stay aligned.
    static Taken take(size_t bytes, size_t ringBytes, Allocate allocate, Release release, Physical physical)
    {
        std::array<void*, kTries> aside { };
        unsigned held = 0;
        Taken taken;
        while (taken.tries < kTries) {
            void* block = allocate(kAlign, bytes);
            if (!block)
                break;
            ++taken.tries;
            uintptr_t at = reinterpret_cast<uintptr_t>(block);
            uint32_t first = physical(at);
            if (sameBlock(first, physical(at + bytes - 1))) {
                taken.block = block;
                taken.physical = first;
                taken.oneBlock = true;
                break;
            }
            aside[held++] = block;
        }
        if (!taken.block && held) {
            uintptr_t at = reinterpret_cast<uintptr_t>(aside[held - 1]);
            if (ringBytes && ringsFit(at, bytes, ringBytes, physical)) {
                taken.block = aside[--held];
                taken.physical = physical(at);
            } else
                taken.crossed = true;
        }
        for (unsigned index = 0; index < held; ++index)
            release(aside[index]);
        return taken;
    }
};

} // namespace Media::Audio
