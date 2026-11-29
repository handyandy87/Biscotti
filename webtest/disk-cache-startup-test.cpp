// Compiles the startup branch extracted from the applied patch with native filesystem stand-ins.

#include "DiskCacheLayoutWiiU.h"

#include <cstdarg>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;
using namespace WebCore;

namespace FileSystem {
static bool makeAllDirectories(const std::string& path)
{
    fs::create_directories(path);
    return fs::is_directory(path);
}
}

static void OSReport(const char* format, ...)
{
    va_list args;
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
}

struct Startup {
    std::string m_folder;
    bool m_openOnCard { false };
    bool m_sweepWanted { false };
    bool m_indexDirty { false };
    unsigned m_bucketCount { 16 };
    unsigned m_entryLimit { 150 };
    uint64_t m_storageSizeLimit { 32 * 1024 * 1024 };

    void load(bool buffer)
    {
        DiskCacheIndex index;
#include "DiskCacheFallback.inc"
    }
};

int main()
{
    char temp[] = "/tmp/disk-cache-startup-test-XXXXXX";
    if (!mkdtemp(temp))
        return 1;
    bool ok = true;
    for (bool oldIndex : { false, true }) {
        Startup startup { std::string(temp) + (oldIndex ? "/old/Cache" : "/missing/Cache") };
        for (const char* store : { "IndexedDB", "Application", "CacheStorage" }) {
            auto folder = startup.m_folder + '/' + store + "/origin";
            fs::create_directories(folder);
            std::ofstream(folder + "/database") << "data";
        }
        startup.load(oldIndex);
        ok &= startup.m_openOnCard && startup.m_sweepWanted && startup.m_indexDirty;
        for (const char* store : { "IndexedDB", "Application", "CacheStorage" })
            ok &= fs::file_size(startup.m_folder + '/' + store + "/origin/database") == 4;
        ok &= !fs::exists(fs::path(startup.m_folder).parent_path() / "Cache-trash");
    }
    fs::remove_all(temp);
    printf("disk-cache-startup-test: %s\n", ok ? "ok" : "failed");
    return ok ? 0 : 1;
}
