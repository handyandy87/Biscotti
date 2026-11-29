// The names HOST_MAP in env.txt sends elsewhere: name=address pairs, split by spaces or commas,
// www.example.com=192.0.2.1 for one. A pair without an '=', or with nothing on one side of it, is
// skipped. mappedAddress matches a name whole, never part of one.

#pragma once

#include <string>
#include <utility>
#include <vector>

namespace webtest {

using HostMap = std::vector<std::pair<std::string, std::string>>;

inline HostMap parseHostMap(const std::string& text)
{
    HostMap map;
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find_first_of(" ,\t", at);
        if (end == std::string::npos)
            end = text.size();
        std::string pair = text.substr(at, end - at);
        at = end + 1;
        size_t equals = pair.find('=');
        if (equals == std::string::npos || !equals || equals + 1 == pair.size())
            continue;
        map.emplace_back(pair.substr(0, equals), pair.substr(equals + 1));
    }
    return map;
}

// The address map sends host to, or an empty string for a name it doesn't have.
inline std::string mappedAddress(const HostMap& map, const std::string& host)
{
    for (auto& entry : map) {
        if (entry.first == host)
            return entry.second;
    }
    return { };
}

} // namespace webtest
