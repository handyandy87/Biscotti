// Checks the disk cache's size settings and when it drops an entry:
//
//   disk-cache-limits-test
//
// Exits 1 on any failure.

#include "DiskCacheLimitsWiiU.h"

#include <cstdio>

namespace {

unsigned failures = 0;

void check(bool ok, const char* what)
{
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

constexpr uint64_t mib = 1024 * 1024;

} // namespace

int main()
{
    using namespace WebCore;

    check(diskCacheEntryLimit(nullptr) == 150, "no setting gives 150 entries");
    check(diskCacheEntryLimit("") == diskCacheDefaultEntries, "an empty setting gives the default");
    check(diskCacheEntryLimit("4000") == 4000, "4000 gives 4,000");
    check(diskCacheEntryLimit("16") == 16, "16 is the fewest");
    check(diskCacheEntryLimit("15") == diskCacheDefaultEntries, "under 16 gives the default");
    check(diskCacheEntryLimit("65536") == 65536, "65,536 is the most");
    check(diskCacheEntryLimit("65537") == diskCacheDefaultEntries, "past 65,536 gives the default");
    check(diskCacheEntryLimit("2k") == diskCacheDefaultEntries, "a setting that isn't a number gives the default");
    check(diskCacheEntryLimit("-5") == diskCacheDefaultEntries, "a negative setting gives the default");

    check(!diskCacheByteLimit(nullptr), "no setting keeps the app's size");
    check(!diskCacheByteLimit(""), "an empty setting keeps the app's size");
    check(diskCacheByteLimit("0") && !*diskCacheByteLimit("0"), "0 turns the cache off");
    check(diskCacheByteLimit("64") && *diskCacheByteLimit("64") == 64 * mib, "64 gives 64 MiB");
    check(diskCacheByteLimit("1024") && *diskCacheByteLimit("1024") == 1024 * mib, "1,024 MiB is the most");
    check(!diskCacheByteLimit("1025"), "past 1,024 MiB keeps the app's size");
    check(!diskCacheByteLimit("32MB"), "a setting that isn't a number keeps the app's size");

    // 32 MiB, what the apps ask for, and a limit of 1,024 entries.
    check(!diskCacheOverLimits(32 * mib, 32 * mib, 1024, 1024), "exactly full is within the limits");
    check(diskCacheOverLimits(32 * mib + 1, 32 * mib, 10, 1024), "a byte over drops an entry");
    check(diskCacheOverLimits(1 * mib, 32 * mib, 1025, 1024), "an entry over drops one, however small they are");
    check(!diskCacheOverLimits(0, 32 * mib, 0, 1024), "an empty cache is within the limits");

    // A cache of 5 KB emotes, the case the entry limit is for: 6,710 of them fit in 32 MiB, and the
    // limit stops it at 1,024.
    size_t entries = 0;
    uint64_t bytes = 0;
    for (size_t i = 0; i < 20000; ++i) {
        ++entries;
        bytes += 5000;
        while (diskCacheOverLimits(bytes, 32 * mib, entries, 1024)) {
            --entries;
            bytes -= 5000;
        }
    }
    check(entries == 1024, "small entries stop at the entry limit");

    // Twitch thumbnails at 40 KB: the bytes stop it first, at 838.
    entries = 0;
    bytes = 0;
    for (size_t i = 0; i < 20000; ++i) {
        ++entries;
        bytes += 40000;
        while (diskCacheOverLimits(bytes, 32 * mib, entries, 1024)) {
            --entries;
            bytes -= 40000;
        }
    }
    check(entries == 838, "big entries stop at the byte limit");

    // The same thumbnails at the default entry limit stop at 150, 6 MB, well inside the bytes.
    entries = 0;
    bytes = 0;
    for (size_t i = 0; i < 20000; ++i) {
        ++entries;
        bytes += 40000;
        while (diskCacheOverLimits(bytes, 32 * mib, entries, diskCacheDefaultEntries)) {
            --entries;
            bytes -= 40000;
        }
    }
    check(entries == 150, "thumbnails stop at the default entry limit");

    if (failures) {
        std::fprintf(stderr, "%u failures\n", failures);
        return 1;
    }
    std::printf("disk-cache-limits-test passed\n");
    return 0;
}
