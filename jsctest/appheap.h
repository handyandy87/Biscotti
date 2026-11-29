// JSCTEST_APP_HEAP=1: the heap set-up an app gets from Biscotti::initialize, read from the same
// switches. WEBKIT_BLOCK_POOL is on unless it's 0, and WEBKIT_JS_RAM_MIB is the RAM JavaScriptCore
// plans its collections for, 256 unless set, 0 for all of MEM2. An env.txt JSC_forceRAMSize wins.

#pragma once

#include <cstdlib>
#include <string>

namespace jsctest::appheap {

struct Plan {
    bool blockPool { true };
    // 0 leaves JSC_forceRAMSize alone.
    unsigned ramMiB { 256 };
};

inline Plan plan(const char* blockPool, const char* jsRAMMiB)
{
    Plan result;
    result.blockPool = !(blockPool && blockPool[0] == '0' && !blockPool[1]);
    if (jsRAMMiB && *jsRAMMiB) {
        char* end = nullptr;
        unsigned long value = strtoul(jsRAMMiB, &end, 10);
        if (!*end && value < 2048)
            result.ramMiB = static_cast<unsigned>(value);
    }
    return result;
}

// JSC_forceRAMSize's value for the plan, in bytes, or empty for none.
inline std::string forceRAMSize(const Plan& plan)
{
    return plan.ramMiB ? std::to_string(plan.ramMiB * 1024u * 1024u) : std::string();
}

} // namespace jsctest::appheap
