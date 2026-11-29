// How the curl disk cache sits on the card: the entry files' names and format, index.dat, moving an
// old cache folder aside, and the cleanup that removes files a little at a time on the SD card
// writer. Plain C++ and POSIX file calls, so the Mac test runs all of it against a real folder.
//
// The cache folder holds index.dat and up to 16 bucket folders, 0 to F. Each entry is one file with
// an 8.3 name, F/0A1B2C3D.0: the bucket and the eight hex digits come from the SHA-1 of the URL, and
// the digit after the dot tells apart URLs whose names would be the same. A FAT folder is a plain
// list that every open, create and stat reads through, and a long name takes a slot for every 13
// characters plus one, so short names in small folders keep each of those calls short.

#pragma once

#include "DiskCachePackWiiU.h"

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>
#include <unordered_set>
#include <utility>
#include <vector>

namespace WebCore {

constexpr unsigned diskCacheDefaultBuckets = 16;

// WEBKIT_DISK_CACHE_BUCKETS: 1 puts every entry in the cache folder itself, 16 and 256 spread them
// over that many folders. Anything else gets the default.
inline unsigned diskCacheBucketCount(const char* setting)
{
    if (!setting || !*setting)
        return diskCacheDefaultBuckets;
    if (!std::strcmp(setting, "1"))
        return 1;
    if (!std::strcmp(setting, "16"))
        return 16;
    if (!std::strcmp(setting, "256"))
        return 256;
    return diskCacheDefaultBuckets;
}

// The most URLs that can share one name, the digit after the dot.
constexpr unsigned diskCacheNameSlots = 10;

// The entry's file under the cache folder, from the first 5 bytes of its URL's SHA-1.
inline std::string diskCacheEntryName(const uint8_t* digest, unsigned buckets, unsigned slot)
{
    uint64_t bits = (uint64_t(digest[0]) << 32) | (uint64_t(digest[1]) << 24) | (uint64_t(digest[2]) << 16)
        | (uint64_t(digest[3]) << 8) | digest[4];
    char name[16];
    if (buckets == 256)
        std::snprintf(name, sizeof(name), "%02X/%08X.%u", unsigned(bits >> 32), unsigned(bits & 0xffffffff), slot);
    else if (buckets == 16)
        std::snprintf(name, sizeof(name), "%X/%08X.%u", unsigned(bits >> 36), unsigned((bits >> 4) & 0xffffffff), slot);
    else
        std::snprintf(name, sizeof(name), "%08X.%u", unsigned(bits >> 8), slot);
    return name;
}

inline bool diskCacheIsUpperHex(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F');
}

// A bucket folder's name: one or two hex digits.
inline bool diskCacheIsBucketName(std::string_view name)
{
    if (name.empty() || name.size() > 2)
        return false;
    for (char c : name) {
        if (!diskCacheIsUpperHex(c))
            return false;
    }
    return true;
}

// An entry file's own name, 0A1B2C3D.0.
inline bool diskCacheIsEntryFileName(std::string_view name)
{
    if (name.size() != 10 || name[8] != '.' || name[9] < '0' || name[9] > '9')
        return false;
    for (size_t i = 0; i < 8; ++i) {
        if (!diskCacheIsUpperHex(name[i]))
            return false;
    }
    return true;
}

// An entry's name as index.dat has it, with its bucket folder if it has one, or its pack and offset.
inline bool diskCacheIsEntryName(std::string_view name)
{
    unsigned number;
    uint64_t offset;
    if (diskCacheParsePackEntryName(name, number, offset))
        return true;
    auto slash = name.find('/');
    if (slash == std::string_view::npos)
        return diskCacheIsEntryFileName(name);
    return diskCacheIsBucketName(name.substr(0, slash)) && diskCacheIsEntryFileName(name.substr(slash + 1));
}

// An entry file is 8 bytes, "CCE1" and the header area's length big-endian, then the header area,
// the response's "Name: value" lines padded out with newlines, then the body, then an 8-byte end
// mark, "CCEE" and the body's length big-endian, written once the whole body is in. The area has
// room for a 304's headers to grow, so a revalidation writes over the area and leaves the body
// alone.
constexpr size_t diskCacheEntryPrefixSize = 8;
constexpr size_t diskCacheEndMarkSize = 8;
constexpr uint32_t diskCacheMostHeaderArea = 1024 * 1024;

inline uint32_t diskCacheHeaderArea(size_t headerLength)
{
    return uint32_t((headerLength + 256 + 511) / 512 * 512);
}

// The prefix and the header area, header padded out to area bytes. area must hold the header.
inline std::string diskCacheHeaderBlock(std::string_view header, uint32_t area)
{
    std::string block = "CCE1";
    block.push_back(char(area >> 24));
    block.push_back(char(area >> 16));
    block.push_back(char(area >> 8));
    block.push_back(char(area));
    block.append(header);
    block.append(area - header.size(), '\n');
    return block;
}

inline std::string diskCacheEndMark(uint64_t bodyLength)
{
    std::string mark = "CCEE";
    mark.push_back(char(bodyLength >> 24));
    mark.push_back(char(bodyLength >> 16));
    mark.push_back(char(bodyLength >> 8));
    mark.push_back(char(bodyLength));
    return mark;
}

// The header area's length from the start of an entry file, or nothing when it isn't one.
inline std::optional<uint32_t> diskCacheHeaderAreaOf(const uint8_t* data, size_t length)
{
    if (length < diskCacheEntryPrefixSize || std::memcmp(data, "CCE1", 4))
        return std::nullopt;
    uint32_t area = (uint32_t(data[4]) << 24) | (uint32_t(data[5]) << 16) | (uint32_t(data[6]) << 8) | data[7];
    if (area > diskCacheMostHeaderArea)
        return std::nullopt;
    return area;
}

// Reads an entry file's header area: open, one read for most headers, close. Gives the area's
// length and the headers in it with the padding cut off. offset is where a packed entry starts.
inline bool diskCacheReadHeaderArea(const char* path, uint32_t& area, std::string& headers, uint64_t offset = 0)
{
    int file = ::open(path, O_RDONLY);
    if (file < 0)
        return false;
    if (offset && ::lseek(file, off_t(offset), SEEK_SET) != off_t(offset)) {
        ::close(file);
        return false;
    }
    std::string start(4096, '\0');
    auto got = ::read(file, start.data(), start.size());
    auto found = got > 0 ? diskCacheHeaderAreaOf(reinterpret_cast<const uint8_t*>(start.data()), size_t(got)) : std::nullopt;
    if (found) {
        size_t want = diskCacheEntryPrefixSize + *found;
        start.resize(std::max<size_t>(want, size_t(got)));
        while (size_t(got) < want) {
            auto more = ::read(file, start.data() + got, want - got);
            if (more <= 0)
                break;
            got += more;
        }
        if (size_t(got) < want)
            found = std::nullopt;
    }
    ::close(file);
    if (!found)
        return false;
    area = *found;
    headers.assign(start, diskCacheEntryPrefixSize, *found);
    auto last = headers.find_last_not_of('\n');
    headers.resize(last == std::string::npos ? 0 : last + 1);
    if (!headers.empty())
        headers.push_back('\n');
    return true;
}

// Reads an entry file's body into body, any container with resize and data: open, the file's size,
// one read, close. False when the file isn't a whole entry entryLength bytes long without its end
// mark, the size index.dat has: a file cut short, or one whose body was being written again, has
// no end mark or not that length. A packed entry reads entryLength and its end mark from offset.
template<typename Bytes>
inline bool diskCacheReadBody(const char* path, Bytes& body, uint64_t entryLength, std::optional<uint64_t> offset = std::nullopt)
{
    int file = ::open(path, O_RDONLY);
    if (file < 0)
        return false;
    struct stat info;
    bool whole = !::fstat(file, &info) && info.st_size >= off_t(diskCacheEntryPrefixSize);
    // A file of any other length isn't the entry, so it isn't read into memory to find that out.
    if (whole && !offset && uint64_t(info.st_size) != entryLength + diskCacheEndMarkSize)
        whole = false;
    size_t length = whole ? size_t(info.st_size) : 0;
    if (whole && offset) {
        length = size_t(entryLength + diskCacheEndMarkSize);
        whole = uint64_t(info.st_size) >= *offset + length && ::lseek(file, off_t(*offset), SEEK_SET) == off_t(*offset);
    }
    body.resize(length);
    size_t got = 0;
    while (whole && got < length) {
        auto more = ::read(file, reinterpret_cast<char*>(&body[0]) + got, length - got);
        if (more <= 0)
            whole = false;
        else
            got += size_t(more);
    }
    ::close(file);
    auto area = whole ? diskCacheHeaderAreaOf(reinterpret_cast<const uint8_t*>(&body[0]), length) : std::nullopt;
    size_t skip = area ? diskCacheEntryPrefixSize + *area : 0;
    size_t bodyLength = length - skip - diskCacheEndMarkSize;
    if (!area || length < skip + diskCacheEndMarkSize || length - diskCacheEndMarkSize != entryLength
        || std::memcmp(reinterpret_cast<const char*>(&body[0]) + length - diskCacheEndMarkSize, diskCacheEndMark(bodyLength).data(), diskCacheEndMarkSize)) {
        body.resize(0);
        return false;
    }
    std::memmove(&body[0], reinterpret_cast<const char*>(&body[0]) + skip, bodyLength);
    body.resize(bodyLength);
    return true;
}

// Whether the entry file at path is the length index.dat gives it, end mark included, with one stat
// and no read. A missing file or one cut short isn't. A packed entry needs the pack to reach the
// record's end from offset.
inline bool diskCacheBodyOnCard(const char* path, uint64_t entryLength, std::optional<uint64_t> offset = std::nullopt)
{
    struct stat info;
    if (::stat(path, &info) || info.st_size < 0)
        return false;
    uint64_t want = entryLength + diskCacheEndMarkSize;
    if (offset)
        return uint64_t(info.st_size) >= *offset + want;
    return uint64_t(info.st_size) == want;
}

// Why the entry file at path didn't read as the entry index.dat lists, for a log line, from one stat:
// no file, a length that isn't the index's, or the right length and no end mark or header area.
inline std::string diskCacheBodyProblem(const char* path, uint64_t entryLength, std::optional<uint64_t> offset = std::nullopt)
{
    struct stat info;
    if (::stat(path, &info) || info.st_size < 0)
        return "no file";
    if (diskCacheBodyOnCard(path, entryLength, offset))
        return offset ? "the record's end mark or header area is wrong" : "the end mark or header area is wrong";
    char text[96];
    uint64_t want = entryLength + diskCacheEndMarkSize + offset.value_or(0);
    std::snprintf(text, sizeof(text), "%s is %llu bytes, the index needs %s%llu", offset ? "the pack" : "the file",
        static_cast<unsigned long long>(info.st_size), offset ? "at least " : "", static_cast<unsigned long long>(want));
    return text;
}

// Whether index.dat may list an entry that has finished loading. One whose write failed has no whole
// body on the card. One with writes still queued is fine while the app runs, since they go out ahead
// of the index, but at exit they may be dropped or left when the writer runs out of time.
inline bool diskCacheIndexMayList(bool writeFailed, bool writesQueued, bool exiting)
{
    return !writeFailed && !(writesQueued && exiting);
}

// index.dat: a first line that names the layout and says whether the folder may hold files the
// index doesn't list, then a line per entry, most recently used first.
enum class DiskCacheIndexState { Other, Open, Closed };

inline DiskCacheIndexState diskCacheIndexState(std::string_view firstLine)
{
    if (firstLine == "cache3 closed")
        return DiskCacheIndexState::Closed;
    if (firstLine == "cache3 open")
        return DiskCacheIndexState::Open;
    return DiskCacheIndexState::Other;
}

inline const char* diskCacheIndexFirstLine(bool open)
{
    return open ? "cache3 open\n" : "cache3 closed\n";
}

struct DiskCacheIndexLine {
    std::string url;
    uint64_t size { 0 };
    double expires { 0 };
    // NaN when not known.
    double stored { 0 };
    std::string name;
    // The entry file's header area and the headers in it, "Name: value" lines, so a use of the
    // entry needs no read of its file to know them. area is 0 when the line has none.
    uint32_t area { 0 };
    std::string headers;
};

// Headers the index keeps for an entry: at most this many bytes for one, and this many for all, most
// recently used first. The rest come off the card on first use.
constexpr size_t diskCacheIndexMostHeaders = 4096;
constexpr size_t diskCacheIndexHeaderBudget = 512 * 1024;

// Whether an entry's headers of length bytes go on its line, taking them out of what's left.
inline bool diskCacheIndexTakesHeaders(size_t length, size_t& left)
{
    if (!length || length > diskCacheIndexMostHeaders || length > left)
        return false;
    left -= length;
    return true;
}

// Headers on one index line: backslash, newline, carriage return and tab as \\, \n, \r and \t.
inline void diskCacheEscapeHeaders(std::string& out, std::string_view headers)
{
    for (char c : headers) {
        switch (c) {
        case '\\': out.append("\\\\"); break;
        case '\n': out.append("\\n"); break;
        case '\r': out.append("\\r"); break;
        case '\t': out.append("\\t"); break;
        default: out.push_back(c);
        }
    }
}

inline bool diskCacheUnescapeHeaders(std::string_view text, std::string& headers)
{
    headers.clear();
    headers.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '\\') {
            headers.push_back(text[i]);
            continue;
        }
        if (++i == text.size())
            return false;
        switch (text[i]) {
        case '\\': headers.push_back('\\'); break;
        case 'n': headers.push_back('\n'); break;
        case 'r': headers.push_back('\r'); break;
        case 't': headers.push_back('\t'); break;
        default: return false;
        }
    }
    return true;
}

// URL, size, expiry, stored time (-1 when not known) and name, tab-separated, then the header area
// and the escaped headers when the line keeps them.
inline void diskCacheAppendIndexLine(std::string& index, const DiskCacheIndexLine& line)
{
    char numbers[96];
    std::snprintf(numbers, sizeof(numbers), "\t%llu\t%.17g\t%.17g\t", static_cast<unsigned long long>(line.size), line.expires,
        line.stored == line.stored ? line.stored : -1.0);
    index.append(line.url);
    index.append(numbers);
    index.append(line.name);
    if (line.area && line.headers.size() < line.area) {
        std::snprintf(numbers, sizeof(numbers), "\t%u\t", static_cast<unsigned>(line.area));
        index.append(numbers);
        diskCacheEscapeHeaders(index, line.headers);
    }
    index.push_back('\n');
}

inline bool diskCacheParseIndexLine(std::string_view text, DiskCacheIndexLine& line)
{
    while (!text.empty() && (text.back() == '\r' || text.back() == ' '))
        text.remove_suffix(1);
    // Five fields, or seven when the line keeps the entry's headers. A tab in the headers is escaped.
    std::string_view fields[7];
    unsigned count = 0;
    while (count < 7) {
        auto tab = text.find('\t');
        fields[count++] = text.substr(0, tab);
        if (tab == std::string_view::npos)
            break;
        text = text.substr(tab + 1);
        if (count == 7)
            return false;
    }
    if (count != 5 && count != 7)
        return false;
    if (fields[0].empty() || !diskCacheIsEntryName(fields[4]))
        return false;
    std::string number(fields[1]);
    char* end = nullptr;
    line.size = std::strtoull(number.c_str(), &end, 10);
    if (*end || number.empty())
        return false;
    number = std::string(fields[2]);
    line.expires = std::strtod(number.c_str(), &end);
    if (*end || number.empty())
        return false;
    number = std::string(fields[3]);
    line.stored = std::strtod(number.c_str(), &end);
    if (*end || number.empty())
        return false;
    if (line.stored <= 0)
        line.stored = std::numeric_limits<double>::quiet_NaN();
    line.area = 0;
    line.headers.clear();
    if (count == 7) {
        number = std::string(fields[5]);
        unsigned long area = std::strtoul(number.c_str(), &end, 10);
        std::string headers;
        // A line whose headers don't read keeps its entry, and they come off the card.
        if (!*end && !number.empty() && area && area <= diskCacheMostHeaderArea && diskCacheUnescapeHeaders(fields[6], headers)
            && headers.size() < area) {
            line.area = uint32_t(area);
            line.headers = std::move(headers);
        }
    }
    line.url = std::string(fields[0]);
    line.name = std::string(fields[4]);
    return true;
}

struct DiskCacheIndex {
    DiskCacheIndexState state { DiskCacheIndexState::Other };
    // Most recently used first.
    std::vector<DiskCacheIndexLine> entries;
    // Entry lines left out: past the limit, unreadable, or with a URL or name an earlier line has.
    // Their files are still on the card.
    unsigned leftOut { 0 };
};

// Reads index.dat's text, up to entryLimit entries with files of their own and every packed one. An
// index that isn't this layout's gives no entries and Other.
inline DiskCacheIndex diskCacheReadIndex(std::string_view text, unsigned entryLimit)
{
    DiskCacheIndex index;
    auto end = text.find('\n');
    index.state = diskCacheIndexState(text.substr(0, end));
    if (index.state == DiskCacheIndexState::Other)
        return index;
    std::unordered_set<std::string> urls;
    std::unordered_set<std::string> names;
    unsigned files = 0;
    while (end != std::string_view::npos) {
        text = text.substr(end + 1);
        end = text.find('\n');
        auto lineText = text.substr(0, end);
        if (lineText.empty())
            continue;
        DiskCacheIndexLine line;
        unsigned number;
        uint64_t offset;
        if (!diskCacheParseIndexLine(lineText, line) || urls.count(line.url) || names.count(line.name)
            || (!diskCacheParsePackEntryName(line.name, number, offset) && files++ >= entryLimit)) {
            ++index.leftOut;
            continue;
        }
        urls.insert(line.url);
        names.insert(line.name);
        index.entries.push_back(std::move(line));
    }
    return index;
}

// Makes every missing folder in path.
inline bool diskCacheMakeFolders(const std::string& path)
{
    if (!::mkdir(path.c_str(), 0777) || errno == EEXIST)
        return true;
    auto slash = path.find_last_of('/');
    if (errno != ENOENT || slash == std::string::npos || !slash)
        return false;
    if (!diskCacheMakeFolders(path.substr(0, slash)))
        return false;
    return !::mkdir(path.c_str(), 0777) || errno == EEXIST;
}

// Moves folder, with no slash at the end, into trash as trash/1, or the next number not taken, and
// makes folder again, empty. One rename however many files it holds, and the cleanup deletes them
// later. Says what it did.
enum class DiskCacheMoveResult { Moved, Missing, Failed };
inline DiskCacheMoveResult diskCacheMoveAside(const std::string& folder, const std::string& trash)
{
    auto result = DiskCacheMoveResult::Failed;
    diskCacheMakeFolders(trash);
    for (unsigned n = 1; n < 100; ++n) {
        auto target = trash + '/' + std::to_string(n);
        if (!::rename(folder.c_str(), target.c_str())) {
            result = DiskCacheMoveResult::Moved;
            break;
        }
        if (errno == ENOENT) {
            result = DiskCacheMoveResult::Missing;
            break;
        }
    }
    diskCacheMakeFolders(folder);
    return result;
}

// Removes files a little at a time, one turn per job on the SD card writer: everything under the
// trash folder, then, when sweep is set, the files in the cache folder's buckets that keep says no
// to. A turn opens or removes one folder, reads up to namesPerTurn names, or deletes up to
// deletesPerTurn files, so no one job holds the card long and other file work runs between turns.
class DiskCacheCleanup {
public:
    static constexpr unsigned namesPerTurn = 32;
    static constexpr unsigned deletesPerTurn = 8;

    // keep gets an entry's name as index.dat has it.
    DiskCacheCleanup(std::string folder, std::string trash, bool sweep, std::function<bool(const std::string&)> keep)
        : m_cacheFolder(std::move(folder))
        , m_keep(std::move(keep))
    {
        m_work.emplace_back(std::move(trash), std::string(), Mode::Remove);
        if (sweep)
            m_sweepQueued = true;
    }

    ~DiskCacheCleanup()
    {
        for (auto& work : m_work) {
            if (work.dir)
                ::closedir(work.dir);
        }
    }

    // One turn. False once there's nothing left.
    bool turn()
    {
        if (m_work.empty() && m_sweepQueued) {
            m_sweepQueued = false;
            m_work.emplace_back(m_cacheFolder, std::string(), Mode::SweepRoot);
        }
        if (m_work.empty())
            return false;
        ++m_turns;
        auto& work = m_work.back();
        if (!work.started) {
            work.started = true;
            work.dir = ::opendir(work.path.c_str());
            if (!work.dir)
                m_work.pop_back();
            return true;
        }
        if (work.dir) {
            for (unsigned read = 0; read < namesPerTurn; ++read) {
                auto* item = ::readdir(work.dir);
                if (!item) {
                    ::closedir(work.dir);
                    work.dir = nullptr;
                    break;
                }
                ++m_looked;
                std::string name = item->d_name;
                if (name == "." || name == "..")
                    continue;
                classify(work, std::move(name), item->d_type);
            }
            return true;
        }
        // Folders inside go first, so a folder is empty by the time its own turn removes it.
        if (!work.folders.empty()) {
            auto name = std::move(work.folders.back());
            work.folders.pop_back();
            auto mode = work.mode == Mode::Remove ? Mode::Remove : Mode::SweepBucket;
            m_work.emplace_back(work.path + '/' + name, work.relative + name + '/', mode);
            return true;
        }
        unsigned deleted = 0;
        while (deleted < deletesPerTurn && work.next < work.files.size()) {
            auto& name = work.files[work.next++];
            if (work.mode != Mode::Remove && m_keep(work.relative + name))
                continue;
            if (!::unlink((work.path + '/' + name).c_str()))
                ++m_removed;
            ++deleted;
        }
        if (work.next < work.files.size())
            return true;
        if (work.mode == Mode::Remove) {
            if (!::rmdir(work.path.c_str()))
                ++m_foldersRemoved;
        } else if (work.mode == Mode::SweepRoot)
            m_swept = true;
        m_work.pop_back();
        return true;
    }

    unsigned turns() const { return m_turns; }
    unsigned looked() const { return m_looked; }
    unsigned removed() const { return m_removed; }
    unsigned foldersRemoved() const { return m_foldersRemoved; }
    // The sweep went through every bucket.
    bool swept() const { return m_swept; }

private:
    enum class Mode { Remove, SweepRoot, SweepBucket };
    struct Work {
        Work(std::string path, std::string relative, Mode mode)
            : path(std::move(path))
            , relative(std::move(relative))
            , mode(mode)
        {
        }

        std::string path;
        // The folder's part of an entry's name, "F/" in a bucket.
        std::string relative;
        Mode mode;
        bool started { false };
        DIR* dir { nullptr };
        std::vector<std::string> files;
        std::vector<std::string> folders;
        size_t next { 0 };
    };

    void classify(Work& work, std::string&& name, unsigned char type)
    {
        bool folder = type == DT_DIR;
        if (type == DT_UNKNOWN) {
            struct stat info;
            folder = !::stat((work.path + '/' + name).c_str(), &info) && S_ISDIR(info.st_mode);
        }
        switch (work.mode) {
        case Mode::Remove:
            (folder ? work.folders : work.files).push_back(std::move(name));
            break;
        case Mode::SweepRoot:
            // index.dat and anything else that isn't the cache's own stays. Names an older build
            // left in the folder itself go too, and packs keep doesn't know.
            if (folder ? diskCacheIsBucketName(name) : (diskCacheIsEntryFileName(name) || diskCacheIsPackFileName(name) || endsWith(name, ".header") || endsWith(name, ".content")))
                (folder ? work.folders : work.files).push_back(std::move(name));
            break;
        case Mode::SweepBucket:
            if (!folder)
                work.files.push_back(std::move(name));
            break;
        }
    }

    static bool endsWith(const std::string& name, std::string_view end)
    {
        return name.size() >= end.size() && !name.compare(name.size() - end.size(), end.size(), end);
    }

    std::string m_cacheFolder;
    std::function<bool(const std::string&)> m_keep;
    std::vector<Work> m_work;
    bool m_sweepQueued { false };
    bool m_swept { false };
    unsigned m_turns { 0 };
    unsigned m_looked { 0 };
    unsigned m_removed { 0 };
    unsigned m_foldersRemoved { 0 };
};

} // namespace WebCore
