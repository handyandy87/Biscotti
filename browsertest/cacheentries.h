// How many entries the disk cache's folder holds: the files named like 0A1B2C3D.0 in the cache
// folder and in each folder one level down, which are the bucket folders. index.dat, a .T file that
// is still being written and anything else don't count.

#pragma once

#include <cctype>
#include <dirent.h>
#include <string>

namespace browsertest {

inline bool isCacheEntryName(const std::string& name)
{
    if (name.size() != 10 || name[8] != '.' || !isdigit(static_cast<unsigned char>(name[9])))
        return false;
    for (size_t i = 0; i < 8; ++i) {
        if (!isxdigit(static_cast<unsigned char>(name[i])))
            return false;
    }
    return true;
}

inline unsigned countCacheEntries(const std::string& folder, unsigned depth = 1)
{
    unsigned entries = 0;
    DIR* directory = opendir(folder.c_str());
    if (!directory)
        return 0;
    while (dirent* item = readdir(directory)) {
        std::string name = item->d_name;
        if (name == "." || name == "..")
            continue;
        if (isCacheEntryName(name))
            ++entries;
        else if (depth && name.size() <= 2 && name.find('.') == std::string::npos)
            entries += countCacheEntries(folder + "/" + name, depth - 1);
    }
    closedir(directory);
    return entries;
}

} // namespace browsertest
