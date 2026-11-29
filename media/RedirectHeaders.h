// Which of a request's own headers go along when a redirect leaves the host. A redirect to the same
// scheme, host and port keeps the whole list. To any other origin only the plain content headers in
// kPlain stay; every other line (X-Emby-Token, a bearer, an API key) is dropped, and the list stays
// trimmed for the rest of the redirect chain, even if a later hop comes back. A relative Location
// stays on the current origin.
//
// Internal.

#pragma once

#include <cctype>
#include <string>
#include <vector>

namespace Media {
namespace RedirectHeaders {

// A Location header line's value, as it came after the colon. False for any other line.
inline bool locationValue(const std::string& line, std::string& value)
{
    static const char kName[] = "location:";
    if (line.size() < sizeof(kName) - 1)
        return false;
    for (size_t i = 0; i < sizeof(kName) - 1; ++i) {
        if (std::tolower(static_cast<unsigned char>(line[i])) != kName[i])
            return false;
    }
    value = line.substr(sizeof(kName) - 1);
    return true;
}

// scheme://host:port with the scheme and host lowercased and a default port filled in, or empty when
// the URL has no scheme and host.
inline std::string originOf(const std::string& url)
{
    size_t scheme = url.find("://");
    if (scheme == std::string::npos || !scheme)
        return std::string();
    std::string name = url.substr(0, scheme);
    for (auto& c : name)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    size_t begin = scheme + 3;
    size_t end = url.find_first_of("/?#", begin);
    std::string authority = url.substr(begin, end == std::string::npos ? std::string::npos : end - begin);
    size_t at = authority.rfind('@');
    if (at != std::string::npos)
        authority.erase(0, at + 1);
    std::string host = authority;
    std::string port;
    size_t colon = authority.rfind(':');
    if (colon != std::string::npos && authority.find(']', colon) == std::string::npos) {
        host = authority.substr(0, colon);
        port = authority.substr(colon + 1);
    }
    if (host.empty())
        return std::string();
    for (auto& c : host)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (port.empty())
        port = name == "https" ? "443" : name == "http" ? "80" : std::string();
    return name + "://" + host + (port.empty() ? "" : ":" + port);
}

// The origin a Location value points at, given the origin of the request that got it.
inline std::string nextOrigin(const std::string& current, const std::string& location)
{
    size_t start = location.find_first_not_of(" \t");
    std::string value = start == std::string::npos ? std::string() : location.substr(start);
    if (value.compare(0, 2, "//") == 0) {
        size_t scheme = current.find("://");
        return scheme == std::string::npos ? std::string() : originOf(current.substr(0, scheme + 1) + value);
    }
    size_t scheme = value.find("://");
    size_t slash = value.find_first_of("/?#");
    if (scheme != std::string::npos && (slash == std::string::npos || scheme < slash))
        return originOf(value);
    return current;
}

// The header lines that are safe to send anywhere.
inline bool keepsOffOrigin(const std::string& line)
{
    static const char* const kPlain[] = { "accept", "accept-language", "accept-encoding", "user-agent", "range", "cache-control", "pragma" };
    size_t colon = line.find(':');
    if (colon == std::string::npos)
        return false;
    std::string name = line.substr(0, colon);
    while (!name.empty() && std::isspace(static_cast<unsigned char>(name.back())))
        name.pop_back();
    for (auto& c : name)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (auto* plain : kPlain) {
        if (name == plain)
            return true;
    }
    return false;
}

inline std::vector<std::string> forOtherOrigin(const std::vector<std::string>& lines)
{
    std::vector<std::string> kept;
    for (auto& line : lines) {
        if (keepsOffOrigin(line))
            kept.push_back(line);
    }
    return kept;
}

} // namespace RedirectHeaders
} // namespace Media
