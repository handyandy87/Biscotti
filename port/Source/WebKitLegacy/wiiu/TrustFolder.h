// The PEM files a user drops in <data dir>/trust/ for HTTPS to trust, found and handed to a function
// that adds each one. Plain C++ so the Mac can test it.

#pragma once

#include <algorithm>
#include <cctype>
#include <dirent.h>
#include <functional>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace Biscotti {
namespace TrustFolder {

constexpr size_t kMaxFiles = 32;
constexpr off_t kMaxFileBytes = 1024 * 1024;

// Adds the file at path. Returns false with the reason in what, true with what it did.
using Add = std::function<bool(const std::string& path, std::string& what)>;

// What loadAll found: files it passed to add, and how many of those add took.
struct Result {
    bool folder { false };
    size_t tried { 0 };
    size_t added { 0 };
    size_t skipped { 0 };
};

inline bool hasPemName(const std::string& name)
{
    if (name.size() <= 4 || name[0] == '.')
        return false;
    std::string end = name.substr(name.size() - 4);
    std::transform(end.begin(), end.end(), end.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return end == ".pem";
}

// Every regular *.pem directly in dir, by name. A dot file, a folder and a file in a folder below
// don't count. Empty when there's no folder.
inline std::vector<std::string> pemFiles(const std::string& dir, bool* folder = nullptr)
{
    std::vector<std::string> names;
    DIR* handle = opendir(dir.c_str());
    if (folder)
        *folder = handle;
    if (!handle)
        return names;
    while (auto* entry = readdir(handle)) {
        std::string name = entry->d_name;
        struct stat info;
        if (!hasPemName(name) || stat((dir + "/" + name).c_str(), &info) || !S_ISREG(info.st_mode))
            continue;
        names.push_back(name);
    }
    closedir(handle);
    std::sort(names.begin(), names.end());
    return names;
}

// Hands each *.pem in dir to add, in name order, up to kMaxFiles. A file add refuses, or one over
// kMaxFileBytes, gets one line in log and is skipped.
inline Result loadAll(const std::string& dir, const Add& add, const std::function<void(const std::string&)>& log)
{
    Result result;
    auto names = pemFiles(dir, &result.folder);
    if (names.size() > kMaxFiles) {
        log("trust: " + std::to_string(names.size()) + " files in " + dir + ", reading the first " + std::to_string(kMaxFiles));
        names.resize(kMaxFiles);
    }
    for (auto& name : names) {
        auto path = dir + "/" + name;
        ++result.tried;
        struct stat info;
        std::string what;
        if (!stat(path.c_str(), &info) && info.st_size > kMaxFileBytes) {
            log("trust: skipped " + path + ", over " + std::to_string(kMaxFileBytes / 1024) + " KiB");
            ++result.skipped;
        } else if (add(path, what)) {
            log("trust: " + what);
            ++result.added;
        } else {
            log("trust: skipped " + path + ": " + what);
            ++result.skipped;
        }
    }
    return result;
}

// The engine's roots and every file added so far, in the order they came, as one bundle.
struct Bundle {
    std::string roots;
    std::vector<std::string> files;

    bool has(const std::string& path) const { return std::find(files.begin(), files.end(), path) != files.end(); }

    // Appends path's certificates and hands the whole bundle to save. When save fails the bundle is
    // as it was, so the same file can be added again.
    bool add(const std::string& path, const std::string& certificates, const std::function<bool(const std::string&)>& save)
    {
        size_t before = roots.size();
        roots.append("\n").append(certificates);
        files.push_back(path);
        if (save(roots))
            return true;
        roots.resize(before);
        files.pop_back();
        return false;
    }
};

} // namespace TrustFolder
} // namespace Biscotti
