// How big the curl disk cache gets, in bytes and in entries. Plain C++, so the Mac test checks the
// settings and the decisions.

#pragma once

#include <cstdint>
#include <cstdlib>
#include <optional>

namespace WebCore {

// Every file the cache holds costs the card time to load, sweep and save, more than its bytes do:
// 205 files in one folder loaded and saved fast on the console, 640 to 705 took seconds. 150 entries
// is 150 files, about 10 in each of the 16 bucket folders.
constexpr unsigned diskCacheDefaultEntries = 150;
constexpr unsigned diskCacheFewestEntries = 16;
constexpr unsigned diskCacheMostEntries = 65536;
constexpr uint64_t diskCacheMostMegabytes = 1024;

// WEBKIT_DISK_CACHE_ENTRIES: the most entries, 16 to 65,536. Anything else gets the default.
inline unsigned diskCacheEntryLimit(const char* setting)
{
    if (!setting || !*setting)
        return diskCacheDefaultEntries;
    char* end = nullptr;
    unsigned long value = std::strtoul(setting, &end, 10);
    if (*end || value < diskCacheFewestEntries || value > diskCacheMostEntries)
        return diskCacheDefaultEntries;
    return static_cast<unsigned>(value);
}

// WEBKIT_DISK_CACHE_MB: the most bytes in MiB, in place of what the app asked for, up to 1,024. 0
// turns the disk cache off. Nothing, or anything that isn't a number in range, keeps the app's.
inline std::optional<uint64_t> diskCacheByteLimit(const char* setting)
{
    if (!setting || !*setting)
        return std::nullopt;
    char* end = nullptr;
    unsigned long long value = std::strtoull(setting, &end, 10);
    if (*end || value > diskCacheMostMegabytes)
        return std::nullopt;
    return static_cast<uint64_t>(value) * 1024 * 1024;
}

// Whether the cache has to drop its least recently used entry.
inline bool diskCacheOverLimits(uint64_t bytes, uint64_t byteLimit, size_t entries, unsigned entryLimit)
{
    return bytes > byteLimit || entries > entryLimit;
}

} // namespace WebCore
