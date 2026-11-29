// The FPSCR bits jsctest reports. In the low word mffs gives, NI (FPSCR bit 29) is 0x4 and RN (bits
// 30-31) is 0x3. JavaScript wants NI clear, so a result too small for a normal double comes out
// subnormal and not 0, and RN 0, round to nearest.

#pragma once

#include <cstdint>
#include <cstdio>
#include <string>

namespace jsctest::fpscr {

constexpr uint32_t kNonIEEE = 0x4;
constexpr uint32_t kRounding = 0x3;

inline const char* roundingName(uint32_t value)
{
    static const char* const names[] = { "nearest", "toward zero", "toward +infinity", "toward -infinity" };
    return names[value & kRounding];
}

inline bool readyForJavaScript(uint32_t value)
{
    return !(value & (kNonIEEE | kRounding));
}

inline std::string describe(uint32_t value)
{
    char line[96];
    snprintf(line, sizeof line, "fpscr 0x%08x, non-IEEE mode %s, rounding %s", static_cast<unsigned>(value),
        value & kNonIEEE ? "on" : "off", roundingName(value));
    return line;
}

} // namespace jsctest::fpscr
