#pragma once

// The coreinit calls ExecutableAllocatorWiiU.cpp makes, answered from Console, which the test sets.

#include <cstdint>
#include <string>
#include <vector>

typedef int32_t BOOL;
typedef int64_t OSTime;

struct OSThread {
    int unused;
};

typedef enum OSCodegenSecMode {
    CODEGEN_RW_ = 0,
    CODEGEN_R_X = 1,
} OSCodegenSecMode;

#define OS_THREAD_ATTRIB_AFFINITY_ANY 7u
#define OSTicksToMicroseconds(ticks) (ticks)

struct Console {
    void* areaStart = reinterpret_cast<void*>(0x01800000);
    uint32_t areaSize = 32 * 1024 * 1024;
    uint32_t codegenCore = 1;
    uint32_t coreId = 1;
    uint32_t affinity = 1u << 1;
    bool refuseRX = false;
    bool refuseRW = false;

    // What the calls did.
    int secMode = -1;
    std::vector<int> switches;
    unsigned storedBytes = 0;
    std::vector<std::string> reports;
};

Console& console();

inline void OSGetCodegenVirtAddrRange(void** start, uint32_t* size)
{
    *start = console().areaStart;
    *size = console().areaSize;
}
inline uint32_t OSGetCodegenCore() { return console().codegenCore; }
inline uint32_t OSGetCodegenMode() { return 0x80000000u; }
inline uint32_t OSGetSecCodeGenMode() { return console().secMode < 0 ? 0 : static_cast<uint32_t>(console().secMode); }
inline uint32_t OSGetCoreId() { return console().coreId; }
inline OSThread* OSGetCurrentThread()
{
    static thread_local OSThread t;
    return &t;
}
inline uint32_t OSGetThreadAffinity(OSThread*) { return console().affinity; }
inline const char* OSGetThreadName(OSThread*) { return nullptr; }
inline OSTime OSGetSystemTime() { return 0; }

inline BOOL OSSwitchSecCodeGenMode(OSCodegenSecMode mode)
{
    console().switches.push_back(mode);
    if ((mode == CODEGEN_R_X && console().refuseRX) || (mode == CODEGEN_RW_ && console().refuseRW))
        return 0;
    console().secMode = mode;
    return 1;
}

inline void DCStoreRange(void*, uint32_t size) { console().storedBytes += size; }

void OSReport(const char* format, ...) __attribute__((format(printf, 1, 2)));
