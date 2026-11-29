#pragma once

// Finds the address of a static variable another library keeps to itself, from the code of a
// function that uses it: the first `lis rA, hi` followed by an addi, load or store based on rA.
// The loader relocates both halves, so this gives the address the variable has on the console.

#include <cstdint>

namespace jsctest {

// Returns 0 when the first count instructions have no such pair.
inline uint32_t decodeAnchor(const uint32_t* code, unsigned count)
{
    int highRegister = -1;
    uint32_t high = 0;
    for (unsigned i = 0; i < count; ++i) {
        uint32_t instruction = code[i];
        uint32_t opcode = instruction >> 26;
        uint32_t target = (instruction >> 21) & 31;
        uint32_t base = (instruction >> 16) & 31;
        auto low = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(instruction & 0xffff)));
        // addis rD, 0, hi
        if (opcode == 15 && !base) {
            highRegister = static_cast<int>(target);
            high = instruction << 16;
            continue;
        }
        if (highRegister < 0 || base != static_cast<uint32_t>(highRegister))
            continue;
        // addi, lwz, lwzu, lbz, lbzu, stw, stwu, stb, stbu, lhz, lhzu, lha, lhau, sth, sthu
        if (opcode == 14 || (opcode >= 32 && opcode <= 45))
            return high + low;
    }
    return 0;
}

} // namespace jsctest
