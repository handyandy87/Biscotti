// What every app's engine thread reads and logs the same way: an env.txt switch, an address as the
// log shows it, every address in a line of text, and the "load: at" line with its repeat dropped.
// Plain C++ with no wut or engine includes, so the Mac can test it.
//
// Provisional.

#pragma once

#include <cctype>
#include <cstdlib>
#include <string>

namespace Present {

// value read as a switch: off, 0, false or no is false, on, 1, true or yes is true, in any case.
// Anything else, and no value, is fallback.
inline bool flagValue(const char* value, bool fallback)
{
    if (!value)
        return fallback;
    std::string word;
    for (const char* at = value; *at; ++at)
        word += static_cast<char>(std::tolower(static_cast<unsigned char>(*at)));
    if (word == "off" || word == "0" || word == "false" || word == "no")
        return false;
    if (word == "on" || word == "1" || word == "true" || word == "yes")
        return true;
    return fallback;
}

// The env.txt switch name as flagValue reads it, fallback when it isn't set.
inline bool flag(const char* name, bool fallback)
{
    return flagValue(getenv(name), fallback);
}

// An address as the log shows it: no user name or password, and nothing after ? or #, which is
// where Jellyfin's api_key and a search go. What was cut shows as ?... or #..., and a data: URL
// only as its size.
inline std::string forLog(const std::string& url)
{
    if (!url.compare(0, 5, "data:"))
        return "a data: URL of " + std::to_string(url.size()) + " bytes";
    std::string out = url;
    std::string cut;
    size_t end = out.find_first_of("?#");
    if (end != std::string::npos) {
        cut = out[end] == '?' ? "?..." : "#...";
        out.resize(end);
    }
    size_t scheme = out.find("://");
    if (scheme != std::string::npos) {
        size_t host = scheme + 3;
        size_t at = out.find('@', host);
        if (at != std::string::npos && at < out.find('/', host))
            out.erase(host, at + 1 - host);
    }
    return out + cut;
}

// Every address in a line of text cut the way forLog cuts one, for what a page prints.
inline std::string cutAddresses(const std::string& text)
{
    std::string out;
    size_t at = 0;
    while (at < text.size()) {
        size_t scheme = text.find("://", at);
        if (scheme == std::string::npos) {
            out.append(text, at, std::string::npos);
            break;
        }
        size_t start = scheme;
        while (start > at && (std::isalnum(static_cast<unsigned char>(text[start - 1])) || text[start - 1] == '+' || text[start - 1] == '-' || text[start - 1] == '.'))
            --start;
        size_t end = text.find_first_of(" \t\r\n\"'<>()`", scheme);
        if (end == std::string::npos)
            end = text.size();
        out.append(text, at, start - at);
        out += forLog(text.substr(start, end - start));
        at = end;
    }
    return out;
}

// An address for the "load: at" line: forLog's cut, but a page route in the hash stays, up to its
// ?. Only a route that starts with / or !/ stays, since a hash that starts with a name is
// something like access_token=... and shows as #....
inline std::string loadAddress(const std::string& url)
{
    size_t hash = url.find('#');
    if (hash == std::string::npos || url.compare(0, 5, "data:") == 0)
        return forLog(url);
    std::string route = url.substr(hash + 1);
    bool path = route.compare(0, 1, "/") == 0 || route.compare(0, 2, "!/") == 0;
    std::string head = forLog(url.substr(0, hash));
    if (!path)
        return head + "#...";
    size_t query = route.find('?');
    if (query != std::string::npos)
        route = route.substr(0, query) + "?...";
    return head + "#" + route;
}

// The "load: at" line's text, once for each address in a row. The engine reports a navigation
// more than once with the same address; the second is dropped. forget() lets the next one
// through, for a load of the same address that was asked for again.
class LoadLog {
public:
    // loadAddress(url) when it isn't the one returned last, an empty string when it is.
    std::string at(const std::string& url)
    {
        std::string text = loadAddress(url);
        if (text == m_last)
            return std::string();
        m_last = text;
        return text;
    }

    void forget() { m_last.clear(); }

private:
    std::string m_last;
};

} // namespace Present
