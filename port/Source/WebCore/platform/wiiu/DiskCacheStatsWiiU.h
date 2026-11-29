// What the curl disk cache did over a stretch of time, for the "disk cache: last 60 s" line: uses
// by kind, evictions by cause, and the hosts with the most loads. Plain C++, so the Mac test checks
// the counts and the line's text.

#pragma once

#include <algorithm>
#include <cstdio>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace WebCore {

enum class DiskCacheUse {
    // A fresh entry served with no request.
    Fresh,
    // A 304 served the entry's body.
    Revalidated,
    // The entry's validators went out and a new answer came back.
    Changed,
    // No entry, so the request went out without validators.
    Missed,
};

enum class DiskCacheEviction {
    // The entry limit, one file each, was full.
    Entries,
    // The byte limit was full.
    Bytes,
    // Its pack file was the oldest and a new one took its place.
    PackTurnover,
};

struct DiskCacheHostCounts {
    unsigned fresh { 0 };
    unsigned revalidated { 0 };
    unsigned changed { 0 };
    unsigned missed { 0 };

    unsigned loads() const { return fresh + revalidated + changed + missed; }
};

class DiskCacheStats {
public:
    // Hosts past this many in one stretch go in with the rest, so a page of many hosts can't grow
    // the map without end.
    static constexpr size_t mostHosts = 64;
    static constexpr size_t hostsOnLine = 4;

    void use(DiskCacheUse kind, std::string_view host)
    {
        auto* forHost = hostCounts(host);
        auto bump = [&](DiskCacheHostCounts& counts) {
            switch (kind) {
            case DiskCacheUse::Fresh: ++counts.fresh; break;
            case DiskCacheUse::Revalidated: ++counts.revalidated; break;
            case DiskCacheUse::Changed: ++counts.changed; break;
            case DiskCacheUse::Missed: ++counts.missed; break;
            }
        };
        bump(m_total);
        bump(*forHost);
    }

    void stored(bool inPack)
    {
        ++m_stored;
        if (inPack)
            ++m_packed;
    }

    void evicted(DiskCacheEviction cause)
    {
        switch (cause) {
        case DiskCacheEviction::Entries: ++m_evictedForEntries; break;
        case DiskCacheEviction::Bytes: ++m_evictedForBytes; break;
        case DiskCacheEviction::PackTurnover: ++m_evictedByTurnover; break;
        }
    }

    // An entry whose body wasn't whole on the card when it was used, so it went and the load asked
    // the server.
    void lost() { ++m_lost; }

    bool empty() const
    {
        return !m_total.loads() && !m_lost && !m_stored && !m_evictedForEntries && !m_evictedForBytes && !m_evictedByTurnover;
    }

    const DiskCacheHostCounts& total() const { return m_total; }

    // "disk cache: last 60 s: 12 fresh, 30 revalidated, 4 changed, 40 missed, 0 lost, 38 stored (30 in
    // packs); evicted 22 for the entry limit, 0 for bytes, 0 by pack turnover; 150 entries (90 in packs),
    // 20480 KiB; hosts www.reddit.com 2/10/0/30, ..." with each host's fresh, revalidated, changed and
    // missed counts, most loads first. Returns what snprintf would.
    int format(char* out, size_t size, unsigned seconds, unsigned entries, unsigned packedEntries, unsigned long long bytes) const
    {
        int length = std::snprintf(out, size, "disk cache: last %u s: %u fresh, %u revalidated, %u changed, %u missed, %u lost, %u stored (%u in packs); "
            "evicted %u for the entry limit, %u for bytes, %u by pack turnover; %u entries (%u in packs), %llu KiB",
            seconds, m_total.fresh, m_total.revalidated, m_total.changed, m_total.missed, m_lost, m_stored, m_packed,
            m_evictedForEntries, m_evictedForBytes, m_evictedByTurnover, entries, packedEntries, bytes / 1024);
        std::vector<std::pair<std::string, DiskCacheHostCounts>> hosts(m_hosts.begin(), m_hosts.end());
        std::stable_sort(hosts.begin(), hosts.end(), [](auto& a, auto& b) { return a.second.loads() > b.second.loads(); });
        if (hosts.size() > hostsOnLine)
            hosts.resize(hostsOnLine);
        const char* lead = "; hosts ";
        for (auto& host : hosts) {
            size_t used = length > 0 ? size_t(length) : 0;
            int more = std::snprintf(used < size ? out + used : nullptr, used < size ? size - used : 0, "%s%s %u/%u/%u/%u", lead,
                host.first.c_str(), host.second.fresh, host.second.revalidated, host.second.changed, host.second.missed);
            if (more > 0)
                length += more;
            lead = ", ";
        }
        return length;
    }

private:
    DiskCacheHostCounts* hostCounts(std::string_view host)
    {
        std::string key(host.empty() ? "(none)" : host);
        auto it = m_hosts.find(key);
        if (it != m_hosts.end())
            return &it->second;
        if (m_hosts.size() >= mostHosts)
            key = "(other)";
        return &m_hosts[key];
    }

    DiskCacheHostCounts m_total;
    std::map<std::string, DiskCacheHostCounts> m_hosts;
    unsigned m_lost { 0 };
    unsigned m_stored { 0 };
    unsigned m_packed { 0 };
    unsigned m_evictedForEntries { 0 };
    unsigned m_evictedForBytes { 0 };
    unsigned m_evictedByTurnover { 0 };
};

} // namespace WebCore
