#pragma once

// The Wii U arm of ExecutableAllocator.h from webkitty.patch, with the test as a friend so it can
// make the singleton.

#include "config.h"
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <wtf/MetaAllocator.h>

#define RELEASE_ASSERT(cond) do { if (!(cond)) { fprintf(stderr, "RELEASE_ASSERT(%s)\n", #cond); abort(); } } while (0)

[[noreturn]] void WTFLogAlwaysAndCrash(const char* format, ...) __attribute__((format(printf, 1, 2)));

static constexpr size_t KB = 1024;
static constexpr size_t MB = 1024 * 1024;

namespace JSC {

static constexpr unsigned jitAllocationGranule = 32;

enum JITCompilationEffort { JITCompilationCanFail, JITCompilationMustSucceed };

using ExecutableMemoryHandle = WTF::MetaAllocatorHandle;

class ExecutableAllocatorBase { };

class ExecutableAllocator : public ExecutableAllocatorBase {
public:
    static void initializeUnderlyingAllocator();

    bool isValid() const;
    RefPtr<ExecutableMemoryHandle> allocate(size_t sizeInBytes, JITCompilationEffort);
    bool isValidExecutableMemory(const AbstractLocker&, void* address);
    static size_t committedByteCount();

    bool startWriting(const void* start, size_t sizeInBytes);
    void finishWriting(const void* start, size_t sizeInBytes);
    static bool isWriting();
    static void checkWrite(const void* dst, size_t n);

private:
    friend struct CodegenPoolTest;
    ExecutableAllocator() = default;
};

bool isJITPC(void* pc);

} // namespace JSC
