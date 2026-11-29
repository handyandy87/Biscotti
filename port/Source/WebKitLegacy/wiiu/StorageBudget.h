// The profile's non-localStorage stores share a launch budget. Origins go whole; stores with a
// shared database go as one unit. A clean exit saves totals, invalidated before any store opens.

#pragma once

#include "StorageQuota.h"

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#if defined(__WIIU__)
#include <wiiucompat.h>
#endif

namespace Biscotti::StorageBudget {

using Log = std::function<void(const std::string&)>;
using Sync = std::function<int(int)>;
constexpr uint64_t MiB = 1024 * 1024;
constexpr const char* totalsName = "/storage-totals.txt";

inline uint64_t bytes(const char* value, const Log& warning)
{
    if (!value)
        return 64 * MiB;
    char* end = nullptr;
    errno = 0;
    unsigned long mb = strtoul(value, &end, 10);
    if (*value >= '0' && *value <= '9' && !errno && !*end && mb <= 2047)
        return uint64_t(mb) * MiB;
    warning("storage: invalid STORAGE_BUDGET_MB, keeping 64 MiB");
    return 64 * MiB;
}

struct Entry {
    std::string path;
    struct stat info;
};

using Visit = std::function<bool(const std::string&, const struct stat&)>;

inline bool list(const std::string& path, const Visit& visit)
{
#if defined(__WIIU__)
    return !wiiu_files_list(path.c_str(), [](void* context, const char* name, const struct stat* info) {
        return (*static_cast<const Visit*>(context))(name, *info) ? 0 : 1;
    }, const_cast<Visit*>(&visit));
#else
    DIR* dir = opendir(path.c_str());
    if (!dir)
        return false;
    bool ok = true;
    for (;;) {
        errno = 0;
        auto* item = readdir(dir);
        if (!item) {
            ok = !errno;
            break;
        }
        std::string name = item->d_name;
        if (name == "." || name == "..")
            continue;
        struct stat info;
        if (lstat((path + "/" + name).c_str(), &info) || !visit(name, info)) {
            ok = false;
            break;
        }
    }
    closedir(dir);
    return ok;
#endif
}

inline bool under(const std::string& path, const std::string& root)
{
    return path == root || (path.size() > root.size() && !path.compare(0, root.size(), root) && path[root.size()] == '/');
}

inline bool bounded(const std::string& path)
{
    return under(path, "Cache/IndexedDB") || under(path, "Cache/Application") || under(path, "Cache/CacheStorage");
}

struct Survey {
    uint64_t total { 0 };
    uint64_t stores { 0 };
    std::vector<Entry> entries;
    bool complete { true };
};

inline void walk(const std::string& profile, const std::string& relative, Survey& survey, bool excludeMetadata = true,
    bool collectEntries = true)
{
    if (!list(profile + (relative.empty() ? "" : "/" + relative), [&](const std::string& name, const struct stat& info) {
        std::string path = relative.empty() ? name : relative + "/" + name;
        if (excludeMetadata && (path == "accounts" || path == "storage-totals.txt" || path == "storage-totals.txt.new"))
            return true;
        if (collectEntries)
            survey.entries.push_back({ path, info });
        if (S_ISDIR(info.st_mode))
            walk(profile, path, survey, excludeMetadata, collectEntries);
        else if (info.st_size > 0) {
            survey.total += uint64_t(info.st_size);
            if (bounded(path))
                survey.stores += uint64_t(info.st_size);
        }
        return true;
    }))
        survey.complete = false;
}

// The top origin's IndexedDB files across layouts, including its nested client partitions. This
// runs at a bounded cadence on the IndexedDB queue; IDBServer::diskUsage omits blob and journal files.
inline std::optional<uint64_t> indexedDBOriginBytes(const std::string& root, const std::string& origin)
{
    if (origin.empty() || origin == "." || origin == ".." || origin.find_first_of("/\\") != std::string::npos)
        return std::nullopt;
    Survey survey;
    for (const char* version : { "", "v0/", "v1/" }) {
        std::string path = root + "/" + version + origin;
        struct stat info;
        if (lstat(path.c_str(), &info)) {
            if (errno == ENOENT)
                continue;
            return std::nullopt;
        }
        if (!S_ISDIR(info.st_mode))
            return std::nullopt;
        walk(path, "", survey, false, false);
    }
    return survey.complete ? std::optional<uint64_t>(survey.total) : std::nullopt;
}

inline bool indexedDBFile(StorageQuota::Snapshot& snapshot, const std::string& path, uint64_t bytes)
{
    if (bytes > std::numeric_limits<uint64_t>::max() - snapshot.total)
        return false;
    snapshot.total += bytes;
    auto rest = path;
    if (!rest.compare(0, 3, "v0/") || !rest.compare(0, 3, "v1/"))
        rest.erase(0, 3);
    auto slash = rest.find('/');
    if (slash != std::string::npos)
        snapshot.origins[rest.substr(0, slash)] += bytes;
    return true;
}

// One metadata walk measures every origin together; unknown root files still use profile space.
inline std::optional<StorageQuota::Snapshot> indexedDBBytes(const std::string& root)
{
    struct stat info;
    if (lstat(root.c_str(), &info))
        return errno == ENOENT ? std::make_optional<StorageQuota::Snapshot>() : std::nullopt;
    if (!S_ISDIR(info.st_mode))
        return std::nullopt;
    StorageQuota::Snapshot snapshot;
    std::function<bool(const std::string&)> walk = [&](const std::string& relative) {
        return list(root + (relative.empty() ? "" : "/" + relative), [&](const std::string& name, const struct stat& status) {
            auto path = relative.empty() ? name : relative + "/" + name;
            if (S_ISDIR(status.st_mode))
                return walk(path);
            return status.st_size <= 0 || indexedDBFile(snapshot, path, uint64_t(status.st_size));
        });
    };
    return walk("") ? std::optional<StorageQuota::Snapshot>(std::move(snapshot)) : std::nullopt;
}

inline bool cached(const std::string& profile, Survey& survey)
{
    FILE* file = fopen((profile + totalsName).c_str(), "rb");
    if (!file)
        return false;
    unsigned long long total, stores;
    char path[1024];
    bool ok = fscanf(file, "storage1 %llu %llu\n%1023[^\n]", &total, &stores, path) == 3
        && profile == path && stores <= total;
    fclose(file);
    if (ok) {
        survey.total = total;
        survey.stores = stores;
    }
    return ok;
}

inline bool save(const std::string& profile, const Survey& survey, const Sync& sync)
{
    if (!survey.complete)
        return false;
    std::string path = profile + totalsName;
    FILE* file = fopen((path + ".new").c_str(), "wb");
    if (!file)
        return false;
    bool ok = fprintf(file, "storage1 %llu %llu\n%s\n", static_cast<unsigned long long>(survey.total),
        static_cast<unsigned long long>(survey.stores), profile.c_str()) > 0;
    ok = !fflush(file) && ok;
    ok = !sync(fileno(file)) && ok;
    ok = !fclose(file) && ok;
    if (ok)
        ok = !rename((path + ".new").c_str(), path.c_str());
    return ok;
}

// Uses the walk's paths in reverse order, so no directory is listed twice. Symlinks are unlinked.
inline bool erase(const std::string& root, const std::vector<Entry>& entries, uint64_t& removed)
{
    bool ok = true;
    for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
        std::string path = root + "/" + it->path;
        if (S_ISDIR(it->info.st_mode)) {
            if (rmdir(path.c_str()) && errno != ENOENT)
                ok = false;
        } else if (!unlink(path.c_str()))
            ++removed;
        else if (errno != ENOENT)
            ok = false;
    }
    return ok;
}

inline bool purge(const std::string& path, uint64_t& removed)
{
    struct stat info;
    if (lstat(path.c_str(), &info))
        return errno == ENOENT;
    if (!S_ISDIR(info.st_mode)) {
        if (unlink(path.c_str()))
            return false;
        ++removed;
        return true;
    }
    Survey survey;
    walk(path, "", survey, false);
    if (!survey.complete || !erase(path, survey.entries, removed))
        return false;
    return !rmdir(path.c_str());
}

struct Unit {
    std::vector<std::string> roots;
    uint64_t size { 0 };
    time_t modified { 0 };
};

inline std::map<std::string, Unit> units(const Survey& survey)
{
    std::map<std::string, Unit> result;
    bool sharedIDB = false;
    bool sharedCacheStorage = false;
    for (const auto& entry : survey.entries) {
        if (entry.path == "Cache/CacheStorage/salt" && S_ISDIR(entry.info.st_mode))
            sharedCacheStorage = true;
        if (under(entry.path, "Cache/CacheStorage") && !S_ISDIR(entry.info.st_mode) && entry.path != "Cache/CacheStorage/salt") {
            auto slash = entry.path.find('/', sizeof("Cache/CacheStorage/") - 1);
            if (slash == std::string::npos)
                sharedCacheStorage = true;
        }
        if (under(entry.path, "Cache/IndexedDB") && !S_ISDIR(entry.info.st_mode)) {
            if (entry.path.size() < sizeof("Cache/IndexedDB/")) {
                sharedIDB = true;
                continue;
            }
            auto rest = entry.path.substr(sizeof("Cache/IndexedDB/") - 1);
            if (rest.find('/') == std::string::npos)
                sharedIDB = true;
        }
    }
    for (const auto& entry : survey.entries) {
        if (!bounded(entry.path))
            continue;
        std::string root, key;
        if (under(entry.path, "Cache/Application"))
            key = root = "Cache/Application";
        else if (under(entry.path, "Cache/CacheStorage")) {
            if (sharedCacheStorage)
                key = root = "Cache/CacheStorage";
            else {
                std::string prefix = "Cache/CacheStorage/";
                if (entry.path.size() < prefix.size() || entry.path == prefix + "salt")
                    continue;
                root = entry.path.substr(0, entry.path.find('/', prefix.size()));
                key = root;
            }
        }
        else if (sharedIDB)
            key = root = "Cache/IndexedDB";
        else {
            std::string prefix = "Cache/IndexedDB/";
            if (entry.path.size() <= prefix.size())
                continue;
            auto rest = entry.path.substr(prefix.size());
            auto slash = rest.find('/');
            std::string first = rest.substr(0, slash);
            if (first == "v0" || first == "v1") {
                if (slash == std::string::npos)
                    continue;
                prefix += first + "/";
                rest.erase(0, slash + 1);
            }
            auto origin = rest.substr(0, rest.find('/'));
            root = prefix + origin;
            key = "idb:" + origin;
        }
        auto& unit = result[key];
        if (std::find(unit.roots.begin(), unit.roots.end(), root) == unit.roots.end())
            unit.roots.push_back(root);
        if (!S_ISDIR(entry.info.st_mode) && entry.info.st_size > 0)
            unit.size += uint64_t(entry.info.st_size);
        unit.modified = std::max(unit.modified, entry.info.st_mtime);
    }
    return result;
}

struct Result {
    uint64_t before { 0 };
    uint64_t after { 0 };
    uint64_t removed { 0 };
    unsigned evicted { 0 };
    bool scanned { false };
    bool complete { true };
    std::optional<StorageQuota::Snapshot> indexedDB;
};

inline Result prepare(const std::string& profile, uint64_t budget, const Log& warning, Survey* initial = nullptr,
    Result result = { }, bool trashPurged = false)
{
    if (!trashPurged) {
        result.complete = purge(profile + "/Cache-trash", result.removed);
        result.complete = purge(profile + "/Storage-trash", result.removed) && result.complete;
    }
    Survey survey = initial ? std::move(*initial) : Survey { };
    bool known = initial || cached(profile, survey);
    if (unlink((profile + totalsName).c_str()) && errno != ENOENT) {
        warning("storage: can't invalidate totals, storage sweep skipped");
        result.complete = false;
        return result;
    }
    result.scanned = !survey.entries.empty();
    if (budget && (!known || (survey.stores > budget && survey.entries.empty()))) {
        survey = { };
        walk(profile, "", survey);
        result.scanned = true;
    }
    result.before = result.after = survey.stores;
    result.complete = result.complete && survey.complete;
    std::vector<std::string> retired;
    if (budget && survey.complete && survey.stores > budget) {
        auto grouped = units(survey);
        std::vector<Unit> oldest;
        for (auto& pair : grouped)
            oldest.push_back(std::move(pair.second));
        std::stable_sort(oldest.begin(), oldest.end(), [](const Unit& a, const Unit& b) { return a.modified < b.modified; });
        for (const auto& unit : oldest) {
            if (result.after <= budget)
                break;
            bool removed = true;
            for (const auto& root : unit.roots) {
                std::string trash = profile + "/Storage-trash";
                mkdir(trash.c_str(), 0777);
                // Retire a whole directory before unlinking any database or its sidecars.
                if (rename((profile + "/" + root).c_str(), (trash + "/origin").c_str())) {
                    removed = false;
                    break;
                }
                retired.push_back(root);
                std::vector<Entry> entries;
                for (const auto& entry : survey.entries) {
                    if (under(entry.path, root))
                        entries.push_back({ "Storage-trash/origin" + entry.path.substr(root.size()), entry.info });
                }
                if (!erase(profile, entries, result.removed)) {
                    removed = false;
                    break;
                }
                rmdir(trash.c_str());
            }
            if (!removed) {
                result.complete = false;
                break;
            }
            result.after -= unit.size;
            ++result.evicted;
        }
    }
    if (budget && result.after > budget)
        result.complete = false;
    if (survey.complete && (result.scanned || !result.after)) {
        result.indexedDB.emplace();
        for (const auto& entry : survey.entries) {
            if (S_ISDIR(entry.info.st_mode) || entry.info.st_size <= 0 || !under(entry.path, "Cache/IndexedDB"))
                continue;
            if (std::any_of(retired.begin(), retired.end(), [&](const std::string& root) { return under(entry.path, root); }))
                continue;
            auto relative = entry.path == "Cache/IndexedDB" ? std::string() : entry.path.substr(sizeof("Cache/IndexedDB/") - 1);
            if (!indexedDBFile(*result.indexedDB, relative, uint64_t(entry.info.st_size))) {
                result.indexedDB.reset();
                break;
            }
        }
    }
    if (result.removed || result.evicted)
        warning("storage: removed " + std::to_string(result.evicted) + " origin groups, " + std::to_string(result.removed)
            + " files including trash, stores " + std::to_string(result.before) + " -> " + std::to_string(result.after)
            + " bytes, budget " + std::to_string(budget));
    if (!result.complete)
        warning("storage: sweep incomplete, unreadable or unremovable data kept");
    return result;
}

inline void remember(const std::string& profile, const Sync& sync)
{
    Survey survey;
    walk(profile, "", survey);
    save(profile, survey, sync);
}

inline Survey profiles(const std::string& data, const std::string& active, const Log& info, const Sync& sync)
{
    Survey current;
    bool haveCurrent = false;
    unsigned count = 0;
    uint64_t total = 0;
    bool complete = true;
    struct stat accounts;
    if (!lstat((data + "/accounts").c_str(), &accounts) && S_ISDIR(accounts.st_mode)) {
        complete = list(data + "/accounts", [&](const std::string& name, const struct stat& status) {
            if (!S_ISDIR(status.st_mode))
                return true;
            ++count;
            auto profile = data + "/accounts/" + name;
            Survey survey;
            if (!cached(profile, survey)) {
                walk(profile, "", survey);
                if (profile != active)
                    save(profile, survey, sync);
            }
            total += survey.total;
            complete = complete && survey.complete;
            if (profile == active) {
                current = std::move(survey);
                haveCurrent = true;
            }
            return true;
        }) && complete;
    }
    info("storage: " + std::to_string(count) + " profile folders, " + std::to_string(total) + " bytes combined"
        + (complete ? "" : " (incomplete)"));
    if (!haveCurrent) {
        if (!cached(active, current))
            walk(active, "", current);
    }
    return current;
}

} // namespace Biscotti::StorageBudget
