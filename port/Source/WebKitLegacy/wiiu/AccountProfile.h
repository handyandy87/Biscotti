// One Wii U account's web profile: cookies, web storage, IndexedDB and the caches, in a folder of its
// own under the data folder, <data>/accounts/<persistent id in hex>. The first account to start with
// a shared profile in the data folder takes it over, and every account after it starts empty. The
// data folder's fonts and trust folders stay shared. Header only, POSIX calls only, so the Mac test
// runs the same code against a scratch folder.

#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <functional>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace AccountProfile {

using Log = std::function<void(const std::string&)>;
// Syncs a file descriptor before it returns, 0 when it did.
using Sync = std::function<int(int)>;

// What stays in the data folder for every account.
inline bool shared(const char* name)
{
    return !strcmp(name, "fonts") || !strcmp(name, "trust") || !strcmp(name, "accounts");
}

inline std::string hex(uint32_t id)
{
    char text[9];
    snprintf(text, sizeof(text), "%08x", static_cast<unsigned>(id));
    return text;
}

inline std::string folder(const std::string& data, uint32_t id)
{
    return data + "/accounts/" + hex(id);
}

inline bool exists(const std::string& path)
{
    struct stat info;
    return !stat(path.c_str(), &info);
}

// The id the claim file holds, 0 for none or one that doesn't read.
inline uint32_t claimedBy(const std::string& claim)
{
    unsigned id = 0;
    if (FILE* file = fopen(claim.c_str(), "rb")) {
        if (fscanf(file, "%8x", &id) != 1)
            id = 0;
        fclose(file);
    }
    return id;
}

// The data folder's entries that belong to the shared profile.
inline std::vector<std::string> sharedProfile(const std::string& data)
{
    std::vector<std::string> names;
    if (DIR* directory = opendir(data.c_str())) {
        while (dirent* entry = readdir(directory)) {
            if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, "..") && !shared(entry->d_name))
                names.push_back(entry->d_name);
        }
        closedir(directory);
    }
    return names;
}

// The folder for account id's profile, made if it isn't there. data itself for id 0, which is how
// the account service says it can't tell, and when the folder or the claim can't be made. The
// first account here takes the shared profile over: the claim file gets its id first, then each
// entry moves over by rename, and a later start of the same account moves what a cut-off start
// left. An entry the profile already has stays where it is. Any other account leaves the shared
// profile alone. log says what was done. sync syncs the claim before anything moves; it has to sync
// at once, on a thread whose fsyncs are deferred too.
inline std::string prepare(const std::string& data, uint32_t id, const Log& log, const Sync& sync = [](int fd) { return fsync(fd); })
{
    if (!id) {
        log("profile: the account isn't known, the shared profile in " + data + " is used");
        return data;
    }
    std::string accounts = data + "/accounts";
    std::string profile = folder(data, id);
    mkdir(data.c_str(), 0777);
    mkdir(accounts.c_str(), 0777);
    mkdir(profile.c_str(), 0777);
    if (!exists(profile)) {
        log("profile: can't make " + profile + ", the shared profile is used");
        return data;
    }
    auto names = sharedProfile(data);
    std::string claim = accounts + "/claimed";
    uint32_t owner = claimedBy(claim);
    if (!owner && exists(claim)) {
        log("profile: account " + hex(id) + " starts empty, " + claim + " doesn't read");
        return profile;
    }
    if (!owner) {
        if (names.empty()) {
            log("profile: account " + hex(id) + " in " + profile + ", nothing shared to take over");
            return profile;
        }
        FILE* file = fopen(claim.c_str(), "wb");
        bool written = file && fprintf(file, "%s\n", hex(id).c_str()) == 9;
        written = written && !fflush(file) && !sync(fileno(file));
        written = file && !fclose(file) && written;
        if (!written) {
            remove(claim.c_str());
            log("profile: can't write " + claim + ", the shared profile is used");
            return data;
        }
        owner = id;
    }
    if (owner != id) {
        log("profile: account " + hex(id) + " in " + profile + ", the shared profile is account " + hex(owner) + "'s");
        return profile;
    }
    unsigned moved = 0, kept = 0, failed = 0;
    for (const auto& name : names) {
        std::string to = profile + "/" + name;
        if (exists(to))
            ++kept;
        else if (!rename((data + "/" + name).c_str(), to.c_str()))
            ++moved;
        else
            ++failed;
    }
    log("profile: account " + hex(id) + " in " + profile + ", " + std::to_string(moved) + " shared entries moved in, "
        + std::to_string(kept) + " left behind that it has, " + std::to_string(failed) + " that wouldn't move");
    return profile;
}

} // namespace AccountProfile
