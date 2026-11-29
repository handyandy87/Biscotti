// Which local pages get universal access, so their scripts can read any origin: a file: URL whose
// path is under the app's packaged content in /vol/content, or under a folder the app trusted with
// Biscotti::trustLocalFolder. Every other local page, one saved to the SD card say, keeps the file:
// origin's limits. Header only, so the Mac test runs the same code. Engine thread only.

#pragma once

#include <string>
#include <vector>

namespace LocalAccess {

constexpr const char* kPackagedContent = "/vol/content";

inline std::vector<std::string>& trustedFolders()
{
    static auto* folders = new std::vector<std::string>;
    return *folders;
}

// True when path, a file: URL's decoded path, is inside folder, a whole segment at a time, with no
// empty, "." or ".." segment after it.
inline bool inside(const std::string& path, std::string folder)
{
    while (!folder.empty() && folder.back() == '/')
        folder.pop_back();
    if (folder.empty() || folder.front() != '/' || path.size() <= folder.size() + 1
        || path.compare(0, folder.size(), folder) || path[folder.size()] != '/')
        return false;
    if (path.find('\0') != std::string::npos)
        return false;
    size_t start = folder.size() + 1;
    while (start <= path.size()) {
        size_t end = path.find('/', start);
        if (end == std::string::npos)
            end = path.size();
        std::string segment = path.substr(start, end - start);
        if (segment.empty() || segment == "." || segment == "..")
            return false;
        start = end + 1;
    }
    return true;
}

// Adds folder to the trusted ones. False for a folder that isn't an absolute path.
inline bool trust(const std::string& folder)
{
    if (folder.empty() || folder.front() != '/')
        return false;
    trustedFolders().push_back(folder);
    return true;
}

inline bool trusted(const std::string& path)
{
    if (inside(path, kPackagedContent))
        return true;
    for (const auto& folder : trustedFolders()) {
        if (inside(path, folder))
            return true;
    }
    return false;
}

// Whether an app's listed origin still counts for a page: every local page has the origin
// "file://", so that one counts only for a file: page (isFile) whose path is trusted.
inline bool originCounts(const std::string& origin, bool isFile, const std::string& path)
{
    return origin != "file://" || (isFile && trusted(path));
}

} // namespace LocalAccess
