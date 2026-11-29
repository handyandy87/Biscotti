// A URL cut down for a log line: host and path, with no scheme, user, password, query or fragment.
// Media URLs carry signed tokens and API keys in the query, so a log never gets the whole thing.
#pragma once

#include <string>

namespace Media {

inline std::string urlForLog(const std::string& url)
{
    std::string out = url.substr(0, url.find_first_of("?#"));
    size_t scheme = out.find("://");
    if (scheme != std::string::npos)
        out.erase(0, scheme + 3);
    size_t user = out.find('@');
    if (user != std::string::npos && user < out.find('/'))
        out.erase(0, user + 1);
    return out;
}

} // namespace Media
