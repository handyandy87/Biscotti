// The discovery host names the console's Miiverse library can hold, and a search for them in a
// block of its memory. The host list is the whole space: the swap a revival's patch does only moves
// that one string, so Nintendo's, Protarium's two, Juxt's and Rose's spellings are all there are.
// Plain C++, so the Mac tests run it, and the post service and the Test Client share it.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace Biscotti {

// What a library's slot can point at: Nintendo's service, then the revivals. Indexes into
// kMiiverseServices.
constexpr int kNintendoService = 0;
constexpr int kProtaverseService = 1;
constexpr int kJuxtService = 2;
constexpr int kRoseverseService = 3;
constexpr const char* kMiiverseServices[] = { "Nintendo", "Protaverse", "Juxt", "Roseverse" };
constexpr size_t kMiiverseServiceCount = sizeof(kMiiverseServices) / sizeof(kMiiverseServices[0]);

struct MiiverseHost {
    const char* name;
    // The service it belongs to. A service can have more than one name, and a library holding any
    // of them points at that one service.
    int service;
};

constexpr MiiverseHost kMiiverseHosts[] = {
    { "discovery.olv.nintendo.net", kNintendoService },
    { "disc.protarium.lol", kProtaverseService },
    { "disc.protarium.online", kProtaverseService },
    { "discovery.olv.pretendo.cc", kJuxtService },
    { "disco.olv.projectrose.cafe", kRoseverseService },
};
constexpr size_t kMiiverseHostCount = sizeof(kMiiverseHosts) / sizeof(kMiiverseHosts[0]);

inline const char* hostLabel(size_t host) { return kMiiverseServices[kMiiverseHosts[host].service]; }

struct HostScan {
    // How many times each host in kMiiverseHosts turned up.
    int hits[kMiiverseHostCount] { };

    // The hits of all of one service's names.
    int serviceHits(int service) const
    {
        int count = 0;
        for (size_t i = 0; i < kMiiverseHostCount; ++i) {
            if (kMiiverseHosts[i].service == service)
                count += hits[i];
        }
        return count;
    }

    // How many services turned up, each counted once however many of its names did.
    int servicesFound() const
    {
        int found = 0;
        for (size_t service = 0; service < kMiiverseServiceCount; ++service)
            found += serviceHits(static_cast<int>(service)) > 0;
        return found;
    }

    void add(const HostScan& other)
    {
        for (size_t i = 0; i < kMiiverseHostCount; ++i)
            hits[i] += other.hits[i];
    }
};

inline bool isHostCharacter(uint8_t byte)
{
    return (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || (byte >= '0' && byte <= '9')
        || byte == '.' || byte == '-';
}

// Counts each host in `size` bytes at `data`. A hit has to end inside the block with a byte that
// can't continue a host name, and can't start in the middle of one, so a name cut off by the end
// of the block or by a NUL doesn't count, nor does one that is the tail of a longer name.
inline HostScan scanDiscoveryHosts(const uint8_t* data, size_t size)
{
    HostScan scan;
    if (!data)
        return scan;
    for (size_t host = 0; host < kMiiverseHostCount; ++host) {
        const size_t length = strlen(kMiiverseHosts[host].name);
        if (size <= length)
            continue;
        for (size_t at = 0; at + length < size; ++at) {
            if (data[at] != static_cast<uint8_t>(kMiiverseHosts[host].name[0]))
                continue;
            if (memcmp(data + at, kMiiverseHosts[host].name, length))
                continue;
            if (at > 0 && isHostCharacter(data[at - 1]))
                continue;
            if (isHostCharacter(data[at + length]))
                continue;
            ++scan.hits[host];
        }
    }
    return scan;
}

// "Roseverse" or "Nintendo" for one service, "none" for no host, "mixed (Juxt+Roseverse)" for
// several.
inline std::string scanLabel(const HostScan& scan)
{
    int found = scan.servicesFound();
    if (!found)
        return "none";
    std::string names;
    for (size_t service = 0; service < kMiiverseServiceCount; ++service) {
        if (!scan.serviceHits(static_cast<int>(service)))
            continue;
        if (!names.empty())
            names += "+";
        names += kMiiverseServices[service];
    }
    return found == 1 ? names : "mixed (" + names + ")";
}

// The host names the scan found, "disc.protarium.lol+disc.protarium.online", or "none".
inline std::string scanHostNames(const HostScan& scan)
{
    std::string names;
    for (size_t i = 0; i < kMiiverseHostCount; ++i) {
        if (!scan.hits[i])
            continue;
        if (!names.empty())
            names += "+";
        names += kMiiverseHosts[i].name;
    }
    return names.empty() ? "none" : names;
}

// The one service the scan found, as an index in kMiiverseServices, -1 for none or for several.
inline int singleService(const HostScan& scan)
{
    if (scan.servicesFound() != 1)
        return -1;
    for (size_t service = 0; service < kMiiverseServiceCount; ++service) {
        if (scan.serviceHits(static_cast<int>(service)))
            return static_cast<int>(service);
    }
    return -1;
}

} // namespace Biscotti
