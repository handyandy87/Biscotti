// Where an app's files go on the console, and how much room the card has. The layout is
// <volume>/wiiu/<app>/ with env.txt, log.txt, data/ and packed/ in it, and /vol/content for what
// the .wuhb carries. Pure strings and an injectable free space query, with no WebCore types, so a
// Mac test builds it against a fake folder tree. Nothing here makes a folder or opens a file.
//
// Provisional.

#pragma once

#include "VolumeSpace.h"

#include <sys/statvfs.h>

#include <cstdint>
#include <optional>
#include <string>

namespace Biscotti {

struct StoragePaths {
    std::string app;          // the name the folder is under
    std::string appDirectory; // <volume>/wiiu/<app>
    std::string dataDirectory; // what Biscotti::initialize takes: cookies, web storage, caches
    std::string cacheDirectory; // the HTTP disk cache, inside dataDirectory
    std::string logFile;      // the shared log, and logPreviousFile is the one before it
    std::string logPreviousFile;
    std::string envFile;      // the SD env.txt, read after the content one
    std::string packedDirectory; // loose assets an app may read from the card
    std::string contentDirectory; // the .wuhb's content folder, read only
    std::string contentEnvFile;   // env.txt in the content folder, read first
    std::string resourceDirectory; // what Biscotti::initialize takes as resources, read only
};

constexpr const char* kSDVolume = "/vol/external01";
constexpr const char* kContentVolume = "/vol/content";

// A name that is one plain folder: 1 to 64 characters of letters, digits, '-', '_' and '.', not
// starting with a '.'. Anything else would put files outside the app's folder.
inline bool validAppName(const std::string& name)
{
    if (name.empty() || name.size() > 64 || name[0] == '.')
        return false;
    for (char c : name) {
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.';
        if (!ok)
            return false;
    }
    return true;
}

// The paths for app, or nothing for a name validAppName refuses. sdVolume and contentVolume are
// the two roots; the defaults are the console's, and a test gives a scratch folder.
inline std::optional<StoragePaths> storagePaths(const std::string& app, const std::string& sdVolume = kSDVolume,
    const std::string& contentVolume = kContentVolume)
{
    if (!validAppName(app))
        return std::nullopt;
    StoragePaths paths;
    paths.app = app;
    paths.appDirectory = sdVolume + "/wiiu/" + app;
    paths.dataDirectory = paths.appDirectory + "/data";
    paths.cacheDirectory = paths.dataDirectory + "/Cache";
    paths.logFile = paths.appDirectory + "/log.txt";
    paths.logPreviousFile = paths.appDirectory + "/log.prev.txt";
    paths.envFile = paths.appDirectory + "/env.txt";
    paths.packedDirectory = paths.appDirectory + "/packed";
    paths.contentDirectory = contentVolume;
    paths.contentEnvFile = contentVolume + "/env.txt";
    paths.resourceDirectory = contentVolume + "/resources";
    return paths;
}

// statvfs on path: the blocks a user can still take times the fragment size. Nothing when it fails
// or says 0, which the console does for a folder under a volume's root.
inline std::optional<uint64_t> statvfsFreeBytes(const std::string& path)
{
    struct statvfs info { };
    if (statvfs(path.c_str(), &info) || !info.f_bavail)
        return std::nullopt;
    return static_cast<uint64_t>(info.f_bavail) * (info.f_frsize ? info.f_frsize : info.f_bsize);
}

// Free bytes on the volume path is on. The folder is asked first and then each parent to the
// volume root, with statvfs and then fallback (the console's FSA count, say) for each one. Nothing
// when no one answers.
inline std::optional<uint64_t> freeSpace(const std::string& path, const VolumeSpace::Query& fallback = { })
{
    return VolumeSpace::freeBytes(path, [&fallback](const std::string& candidate) -> std::optional<uint64_t> {
        if (auto bytes = statvfsFreeBytes(candidate))
            return bytes;
        return fallback ? fallback(candidate) : std::nullopt;
    });
}

// Whether LOG_SD_SPACE (its value, or null) asks for the free space count. Only "1" does: the count
// holds up every other SD call for seconds, so it stays off unless asked for.
inline bool freeSpaceLineAsked(const char* logSpace)
{
    return logSpace && logSpace[0] == '1' && !logSpace[1];
}

// One log line: "storage: <app> sd <app folder>, data <data folder>, <N MiB free | free space unknown>".
inline std::string describe(const StoragePaths& paths, const std::optional<uint64_t>& free)
{
    std::string line = "storage: " + paths.app + " at " + paths.appDirectory + ", data " + paths.dataDirectory + ", ";
    if (free)
        line += std::to_string(*free / (1024 * 1024)) + " MiB free";
    else
        line += "free space unknown";
    return line;
}

} // namespace Biscotti
