/*
 * Host names for signed-in sessions: which hosts' responses stay out of the disk cache when their
 * request carried cookies (WEBKIT_COOKIE_NO_STORE_HOSTS, "reddit.com" when unset, off for none),
 * and which cookie domains, storage origins and cache entries a host covers when its data is
 * cleared. A host covers itself and its subdomains. Plain C++, so the Mac test runs it as it is.
 */

#pragma once

#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace WebCore {
namespace SessionHostsWiiU {

inline char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

inline bool sameText(std::string_view a, std::string_view b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (lower(a[i]) != lower(b[i]))
            return false;
    }
    return true;
}

// Whether host covers candidate: the same name or a subdomain of it, any case. A cookie domain's
// leading dot doesn't count.
inline bool covers(std::string_view host, std::string_view candidate)
{
    if (!candidate.empty() && candidate.front() == '.')
        candidate.remove_prefix(1);
    if (host.empty() || candidate.empty())
        return false;
    if (candidate.size() == host.size())
        return sameText(candidate, host);
    return candidate.size() > host.size() + 1 && candidate[candidate.size() - host.size() - 1] == '.'
        && sameText(candidate.substr(candidate.size() - host.size()), host);
}

// A name clearHost takes: letters, digits, dots and hyphens, at least two labels, none empty or
// starting or ending with a hyphen, 253 characters at most. Refuses addresses, ports and paths.
inline bool validHost(std::string_view host)
{
    if (host.empty() || host.size() > 253 || host.find('.') == std::string_view::npos)
        return false;
    size_t start = 0;
    while (start <= host.size()) {
        size_t end = host.find('.', start);
        if (end == std::string_view::npos)
            end = host.size();
        std::string_view label = host.substr(start, end - start);
        if (label.empty() || label.size() > 63 || label.front() == '-' || label.back() == '-')
            return false;
        for (char c : label) {
            bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-';
            if (!ok)
                return false;
        }
        start = end + 1;
    }
    // The last label is a name, not a number, so a dotted address isn't one.
    std::string_view last = host.substr(host.rfind('.') + 1);
    return last.find_first_not_of("0123456789") != std::string_view::npos;
}

// WEBKIT_COOKIE_NO_STORE_HOSTS as getenv answers it: unset is reddit.com, off, 0 or empty is
// none, else names split on commas and spaces, the ones validHost refuses left out.
inline std::vector<std::string> noStoreHosts(const char* value)
{
    if (!value)
        return { "reddit.com" };
    std::vector<std::string> hosts;
    if (!strcmp(value, "off") || !strcmp(value, "0"))
        return hosts;
    std::string_view rest(value);
    while (!rest.empty()) {
        size_t end = rest.find_first_of(", ");
        std::string_view name = rest.substr(0, end);
        if (validHost(name))
            hosts.emplace_back(name);
        if (end == std::string_view::npos)
            break;
        rest.remove_prefix(end + 1);
    }
    return hosts;
}

inline bool listed(const std::vector<std::string>& hosts, std::string_view host)
{
    for (auto& entry : hosts) {
        if (covers(entry, host))
            return true;
    }
    return false;
}

// What clearHost took. cookies is -1 when the host isn't a name validHost takes.
struct Cleared {
    int cookies { 0 };
    int storageOrigins { 0 };
    int memoryOrigins { 0 };
    int cacheEntries { 0 };
};

// Clears host and its subdomains out of store, which has:
//   cookieDomains()          the domain of each cookie, one entry a cookie, HttpOnly ones too
//   deleteCookieDomains(v)   deletes every cookie of those domains, HttpOnly ones too; v starts
//                            with host itself, so a jar that can't read its file yet hears of it
//   storageHosts()           the host of each local storage origin, as of the call
//   deleteStorage(i)         deletes origin i of that list
//   memoryHosts()            the host of each origin the memory cache holds, as of the call
//   deleteMemory(v)          drops those origins' entries, by index in that list
//   deleteCache(host)        drops the disk cache entries of host and its subdomains, returns how many
template<typename Store>
Cleared clearHost(Store& store, std::string_view host)
{
    Cleared cleared;
    if (!validHost(host)) {
        cleared.cookies = -1;
        return cleared;
    }
    std::vector<std::string> domains { std::string(host) };
    for (auto& domain : store.cookieDomains()) {
        if (!covers(host, domain))
            continue;
        ++cleared.cookies;
        bool seen = false;
        for (auto& known : domains)
            seen = seen || known == domain;
        if (!seen)
            domains.push_back(domain);
    }
    store.deleteCookieDomains(domains);

    auto storage = store.storageHosts();
    for (size_t i = 0; i < storage.size(); ++i) {
        if (covers(host, storage[i])) {
            store.deleteStorage(i);
            ++cleared.storageOrigins;
        }
    }

    std::vector<size_t> memory;
    auto memoryHosts = store.memoryHosts();
    for (size_t i = 0; i < memoryHosts.size(); ++i) {
        if (covers(host, memoryHosts[i]))
            memory.push_back(i);
    }
    if (!memory.empty())
        store.deleteMemory(memory);
    cleared.memoryOrigins = static_cast<int>(memory.size());

    cleared.cacheEntries = store.deleteCache(host);
    return cleared;
}

} // namespace SessionHostsWiiU
} // namespace WebCore
