// Recovers replacements before their writers start, then removes superseded copies. No recursion;
// only pass .new or .part names owned by the app. Contents stay for the owner to validate.
//
// Internal.
#pragma once

#include <cerrno>
#include <cstdio>
#include <dirent.h>
#include <initializer_list>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace Biscotti {

inline std::string replacementTarget(const std::string& folder, const char* name)
{
    std::string path = folder + "/" + name;
    return path.substr(0, path.rfind('.'));
}

inline unsigned purgeReplacementFiles(const std::string& folder, std::initializer_list<const char*> names)
{
    unsigned removed = 0;
    for (auto* name : names) {
        struct stat info;
        if (!stat(replacementTarget(folder, name).c_str(), &info) && S_ISREG(info.st_mode)
            && !unlink((folder + "/" + name).c_str()))
            ++removed;
    }
    return removed;
}

// Presence is the recovery check used by FileStorage and the SD writer. A failed promotion leaves
// the replacement in place for the owner's read fallback or next save.
inline unsigned recoverAndPurgeReplacementFiles(const std::string& folder, std::initializer_list<const char*> names)
{
    for (auto* name : names) {
        std::string target = replacementTarget(folder, name);
        struct stat info;
        if (stat(target.c_str(), &info) && errno == ENOENT) {
            std::string replacement = folder + "/" + name;
            if (!stat(replacement.c_str(), &info) && S_ISREG(info.st_mode))
                rename(replacement.c_str(), target.c_str());
        }
    }
    return purgeReplacementFiles(folder, names);
}

// One listing, only for a dedicated cache folder in which every .part belongs to the app.
inline unsigned purgePartFiles(const std::string& folder)
{
    unsigned removed = 0;
    if (DIR* directory = opendir(folder.c_str())) {
        while (dirent* entry = readdir(directory)) {
            std::string name = entry->d_name;
            if (name.size() >= 5 && !name.compare(name.size() - 5, 5, ".part")
                && !unlink((folder + "/" + name).c_str()))
                ++removed;
        }
        closedir(directory);
    }
    return removed;
}

} // namespace Biscotti
