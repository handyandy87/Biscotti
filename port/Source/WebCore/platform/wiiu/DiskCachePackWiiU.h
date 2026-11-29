// Pack files for the curl disk cache's small entries. Plain C++ and POSIX file calls, so the Mac
// test runs all of it against a real folder.
//
// Every file the cache holds costs the card time to load, sweep and save, which is why the entry
// limit is low. A finished entry that's at most diskCachePackMostRecord bytes goes on the end of a
// pack file in the cache folder, PK000001.DAT, as the same bytes its own file would hold: prefix,
// header area, body, end mark. Its name in index.dat is the pack's and the offset, PK000001.DAT@4096,
// and it doesn't count toward the entry limit. A pack takes records until it's full, then the next
// one starts, and once there are diskCachePackFiles the oldest goes with every entry in it. Space an
// entry leaves when it goes is only taken back that way, so the packs hold at most
// diskCachePackFiles * diskCachePackFileBytes.

#pragma once

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>

namespace WebCore {

constexpr size_t diskCachePackMostRecord = 64 * 1024;
constexpr uint64_t diskCachePackFileBytes = 4 * 1024 * 1024;
constexpr unsigned diskCachePackFiles = 4;
// Six digits in the name. Past the last number entries get files of their own again, which is 4 TB
// of records in.
constexpr unsigned diskCachePackMostNumber = 999999;

// WEBKIT_DISK_CACHE_PACK: 1 or on puts small entries in packs. Anything else, or nothing, leaves
// every entry a file of its own.
inline bool diskCachePackEnabled(const char* setting)
{
    return setting && (!std::strcmp(setting, "1") || !std::strcmp(setting, "on"));
}

inline std::string diskCachePackFileName(unsigned number)
{
    char name[16];
    std::snprintf(name, sizeof(name), "PK%06u.DAT", number);
    return name;
}

// PK000001.DAT, and its number.
inline bool diskCacheIsPackFileName(std::string_view name, unsigned* number = nullptr)
{
    if (name.size() != 12 || name.substr(0, 2) != "PK" || name.substr(8) != ".DAT")
        return false;
    unsigned value = 0;
    for (size_t i = 2; i < 8; ++i) {
        if (name[i] < '0' || name[i] > '9')
            return false;
        value = value * 10 + unsigned(name[i] - '0');
    }
    if (!value)
        return false;
    if (number)
        *number = value;
    return true;
}

inline std::string diskCachePackEntryName(unsigned number, uint64_t offset)
{
    return diskCachePackFileName(number) + '@' + std::to_string(offset);
}

// PK000001.DAT@4096, and its pack's number and offset.
inline bool diskCacheParsePackEntryName(std::string_view name, unsigned& number, uint64_t& offset)
{
    auto at = name.find('@');
    if (at == std::string_view::npos || at + 1 == name.size() || name.size() - at > 21 || !diskCacheIsPackFileName(name.substr(0, at), &number))
        return false;
    uint64_t value = 0;
    for (char c : name.substr(at + 1)) {
        if (c < '0' || c > '9')
            return false;
        value = value * 10 + uint64_t(c - '0');
    }
    if (value >= diskCachePackFileBytes)
        return false;
    offset = value;
    return true;
}

// Which pack takes the next record and where. The engine thread only.
class DiskCachePackRing {
public:
    struct Place {
        unsigned number { 0 };
        uint64_t offset { 0 };
        // The pack starts with this record, so its file is made over.
        bool startsPack { false };
        // The oldest pack that goes, 0 when none does.
        unsigned drops { 0 };
    };

    // An entry index.dat lists in a pack, so the ring carries on after the newest one.
    void listed(unsigned number, uint64_t end)
    {
        if (number > m_number) {
            m_number = number;
            m_end = 0;
        }
        if (number == m_number && end > m_end)
            m_end = end;
    }

    // The writer found the current pack shorter than the ring has it, so the next record starts a
    // new one.
    void markBroken() { m_broken = true; }

    // Where a record of length bytes goes. Nothing when it's too big for a pack.
    bool place(size_t length, Place& place)
    {
        if (!length || length > diskCachePackMostRecord)
            return false;
        place = { };
        if (!m_number || m_broken || m_end + length > diskCachePackFileBytes) {
            if (m_number >= diskCachePackMostNumber)
                return false;
            ++m_number;
            m_end = 0;
            m_broken = false;
            place.startsPack = true;
            place.drops = m_number > diskCachePackFiles ? m_number - diskCachePackFiles : 0;
        }
        place.number = m_number;
        place.offset = m_end;
        m_end += length;
        return true;
    }

    // Whether pack number is one of the ones kept.
    bool live(unsigned number) const
    {
        if (!m_number || !number || number > m_number)
            return false;
        return m_number - number < diskCachePackFiles;
    }

    unsigned current() const { return m_number; }
    uint64_t end() const { return m_end; }

private:
    unsigned m_number { 0 };
    uint64_t m_end { 0 };
    bool m_broken { false };
};

// Writes a record at offset in the pack at path: a new pack is made over first, and an old one has
// to reach offset already, since the console can't seek past the end of a file. False when it
// didn't all go out, or when the pack was short, which shortPack says.
inline bool diskCacheWritePackRecord(const char* path, uint64_t offset, bool startsPack, const uint8_t* data, size_t length, bool* shortPack = nullptr)
{
    if (shortPack)
        *shortPack = false;
    int file = ::open(path, startsPack ? (O_WRONLY | O_CREAT | O_TRUNC) : (O_WRONLY | O_CREAT), 0666);
    if (file < 0)
        return false;
    bool ok = true;
    if (offset) {
        struct stat info;
        if (::fstat(file, &info) || uint64_t(info.st_size) < offset) {
            ok = false;
            if (shortPack)
                *shortPack = true;
        } else if (::lseek(file, off_t(offset), SEEK_SET) != off_t(offset))
            ok = false;
    }
    while (ok && length) {
        auto wrote = ::write(file, data, length);
        if (wrote <= 0)
            ok = false;
        else {
            data += wrote;
            length -= size_t(wrote);
        }
    }
    ::close(file);
    return ok;
}

} // namespace WebCore
