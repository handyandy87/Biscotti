/*
 * The two files the engine's start reads or writes before WebKit runs: ICU's data, read whole into
 * memory (on a thread, so the steps that don't need ICU overlap it), and the stub that stands in for
 * each system font's file. Plain C++ with the clock passed in, so the Mac test runs the file work.
 */

#pragma once

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <sys/stat.h>

#if defined(__powerpc__)
#include <malloc.h>
#endif

namespace Biscotti {

inline void* alignedBlock(size_t alignment, size_t size)
{
#if defined(__powerpc__)
    return memalign(alignment, size);
#else
    void* block = nullptr;
    return posix_memalign(&block, alignment, size) ? nullptr : block;
#endif
}

struct ICURead {
    std::string path;
    void* data { nullptr };
    long size { 0 };
    std::string error;
    double readMs { 0 };
};

// The whole file into memory aligned for the file system's direct reads. now is the clock in ms.
inline void readICUData(ICURead& read, double (*now)())
{
    double start = now();
    FILE* file = fopen(read.path.c_str(), "rb");
    if (!file) {
        read.error = "none at " + read.path;
        return;
    }
    fseek(file, 0, SEEK_END);
    read.size = ftell(file);
    fseek(file, 0, SEEK_SET);
    read.data = read.size > 0 ? alignedBlock(16, read.size) : nullptr;
    if (!read.data || fread(read.data, 1, read.size, file) != static_cast<size_t>(read.size)) {
        read.error = "couldn't read " + read.path;
        free(read.data);
        read.data = nullptr;
    }
    fclose(file);
    read.readMs = now() - start;
}

// What a stub font file holds. FreeType opens the path from memory, so the file only has to be there
// and not empty.
constexpr char kFontStub[] = "memory font file\n";
constexpr uint32_t kFontStubSize = sizeof(kFontStub) - 1;

inline bool writeFontStub(const std::string& path)
{
    FILE* file = fopen(path.c_str(), "wb");
    if (!file)
        return false;
    bool written = fwrite(kFontStub, 1, kFontStubSize, file) == kFontStubSize;
    fclose(file);
    return written;
}

// Whether the file at path is already what the start would write: the stub, or in a full-copy run
// the font's own size. A file cut short, or a full copy from before the stubs, isn't.
inline bool fontFileCurrent(const std::string& path, bool stub, uint32_t fontSize)
{
    struct stat info;
    return !stat(path.c_str(), &info) && static_cast<uint32_t>(info.st_size) == (stub ? kFontStubSize : fontSize);
}

}
