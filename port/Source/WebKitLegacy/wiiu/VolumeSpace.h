// Free bytes on a data folder's volume. FSA answers for a volume's root and not always for a
// folder under it, so the folder is tried first and then each parent down to the root. No WebCore
// types, so a Mac test builds it alone.

#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace VolumeSpace {

// The path, then each parent of it, ending at the volume root: /vol/external01 for a path under
// it, or the first component of any other absolute path.
inline std::vector<std::string> candidates(const std::string& path)
{
    std::vector<std::string> list;
    std::string current = path;
    while (current.size() > 1 && current.back() == '/')
        current.pop_back();
    if (current.empty())
        return list;
    size_t rootEnd = 0;
    if (current.rfind("/vol/", 0) == 0) {
        rootEnd = current.find('/', 5);
    } else if (current[0] == '/') {
        rootEnd = current.find('/', 1);
    }
    if (rootEnd == std::string::npos)
        rootEnd = current.size();
    while (true) {
        list.push_back(current);
        if (current.size() <= rootEnd || rootEnd == 0)
            break;
        size_t slash = current.rfind('/');
        if (slash == std::string::npos || slash < rootEnd)
            break;
        current.resize(slash);
    }
    return list;
}

using Query = std::function<std::optional<uint64_t>(const std::string&)>;

// The first answer above 0 from query, asked of each candidate in turn. A folder's 0 isn't
// trusted, but the volume root's is: the card is full.
inline std::optional<uint64_t> freeBytes(const std::string& path, const Query& query)
{
    auto list = candidates(path);
    for (size_t i = 0; i < list.size(); ++i) {
        auto bytes = query(list[i]);
        if (bytes && (*bytes || i + 1 == list.size()))
            return bytes;
    }
    return std::nullopt;
}

} // namespace VolumeSpace
