// Small files on the SD card by open, read, write and close, never FILE*: newlib's fclose holds the
// lock every fopen in the program takes across the card's flush and close. writeFileAtomic puts a
// file down whole or not at all: the bytes go to <path><suffix> (.part unless AtomicOptions says
// otherwise) and a rename puts them in place, so the old file stays until the new one is complete.
// writeFile writes in place, for a file its reader checks or fetches again. Plain POSIX, so the Mac
// can test it.
//
// Internal.

#pragma once

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <vector>

// The rename writeFileAtomic calls; a test sets it to one that fails.
#ifndef PRESENT_CARD_RENAME
#define PRESENT_CARD_RENAME ::rename
#endif

#ifdef __WIIU__
// The engine's files.c, when the app links it: it syncs at once even on a thread whose fsyncs go to
// the SD card writer, where fsync returns at once and a file closed first gets no sync.
extern "C" int wiiu_files_fsync_here(int fd) __attribute__((weak));
#endif

namespace Present {

// fsync that has the bytes on the card when it returns, on any thread.
inline int syncNow(int fd)
{
#ifdef __WIIU__
    if (wiiu_files_fsync_here)
        return wiiu_files_fsync_here(fd);
#endif
    return ::fsync(fd);
}

inline bool writeAll(int fd, const void* data, size_t size)
{
    auto* at = static_cast<const char*>(data);
    while (size) {
        ssize_t wrote = ::write(fd, at, size);
        if (wrote < 0 && errno == EINTR)
            continue;
        if (wrote <= 0)
            return false;
        at += wrote;
        size -= static_cast<size_t>(wrote);
    }
    return true;
}

// Up to most bytes from fd into buffer: how many. Each read asks for all that's left: on the
// console one past 64 KiB goes to FSA straight into the buffer, 1 MiB a call, where one of up to
// 64 KiB into a buffer that isn't 64-byte aligned is copied through an aligned one. A short read
// goes on to the next one, and a read that gives 0 or fails ends it.
inline size_t readAllUpTo(int fd, void* buffer, size_t most)
{
    auto* at = static_cast<char*>(buffer);
    size_t got = 0;
    while (got < most) {
        ssize_t read = ::read(fd, at + got, most - got);
        if (read < 0 && errno == EINTR)
            continue;
        if (read <= 0)
            break;
        got += static_cast<size_t>(read);
    }
    return got;
}

// Up to most bytes of the file into buffer: how many, or -1 when it won't open. A file past most
// is cut at most.
inline ssize_t readFileUpTo(const std::string& path, void* buffer, size_t most)
{
    int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0)
        return -1;
    size_t got = readAllUpTo(fd, buffer, most);
    ::close(fd);
    return static_cast<ssize_t>(got);
}

template<typename Bytes>
inline bool readFileInto(const std::string& path, Bytes& out, size_t most)
{
    out.clear();
    int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0)
        return false;
    struct stat info { };
    int error = 0;
    if (::fstat(fd, &info) != 0)
        error = errno;
    else if (!S_ISREG(info.st_mode))
        error = EISDIR;
    else if (static_cast<uint64_t>(info.st_size) > most)
        error = EFBIG;
    if (!error) {
        out.resize(static_cast<size_t>(info.st_size));
        if (readAllUpTo(fd, out.data(), out.size()) != out.size())
            error = EIO;
    }
    ::close(fd);
    if (error) {
        out.clear();
        errno = error;
    }
    return !error;
}

// The whole file into out, sized by fstat so it's one read. False, with out empty and errno set,
// for a file that won't open (open's errno, ENOENT when it isn't there), one that isn't a regular
// file such as a folder (EISDIR), one past most bytes (EFBIG, nothing read) and one that reads back
// shorter than its size (EIO). A file of exactly most bytes reads.
inline bool readFile(const std::string& path, std::string& out, size_t most)
{
    return readFileInto(path, out, most);
}

inline bool readFile(const std::string& path, std::vector<uint8_t>& out, size_t most)
{
    return readFileInto(path, out, most);
}

// Writes the file in place: open with O_TRUNC, write all, close. A failed write removes what it
// put down. A power cut or a read on another thread partway through can still find part of the
// file, so its reader checks what it gets.
inline bool writeFile(const std::string& path, const void* data, size_t size)
{
    int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
        return false;
    bool ok = writeAll(fd, data, size);
    ok = ::close(fd) == 0 && ok;
    if (!ok)
        ::remove(path.c_str());
    return ok;
}

inline bool writeFile(const std::string& path, const std::string& bytes)
{
    return writeFile(path, bytes.data(), bytes.size());
}

// How writeFileAtomic saves. suffix names the temp file next to path: .part for TwitchU's lists,
// .new for the engine's convention that Biscotti::recoverAndPurgeReplacementFiles finishes at
// start. sync puts the temp file's bytes on the card with syncNow before the rename, the way
// Connect's FileStorage and the engine's SD writer (deps/compat/sdwrite.c) sync theirs, so the new
// bytes are there before the old file can go.
struct AtomicOptions {
    std::string suffix { ".part" };
    bool sync { false };
};

inline bool writeFileAtomic(const std::string& path, const void* data, size_t size, const AtomicOptions& options = AtomicOptions())
{
    std::string part = path + options.suffix;
    int fd = ::open(part.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
        return false;
    bool ok = writeAll(fd, data, size);
    if (ok && options.sync)
        ok = syncNow(fd) == 0;
    ok = ::close(fd) == 0 && ok;
    if (!ok) {
        ::remove(part.c_str());
        return false;
    }
    if (PRESENT_CARD_RENAME(part.c_str(), path.c_str()) == 0)
        return true;
    // A card that won't rename over a file: the old one goes only now, and when the rename still
    // fails the complete temp file stays for atomicReadPath.
    ::remove(path.c_str());
    return PRESENT_CARD_RENAME(part.c_str(), path.c_str()) == 0;
}

inline bool writeFileAtomic(const std::string& path, const std::string& bytes, const AtomicOptions& options = AtomicOptions())
{
    return writeFileAtomic(path, bytes.data(), bytes.size(), options);
}

inline bool isFile(const std::string& path)
{
    struct stat info { };
    return ::stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode);
}

// The file to read for one writeFileAtomic wrote with the same options: the temp file when the old
// file is gone and the rename didn't put the new one in place.
inline std::string atomicReadPath(const std::string& path, const AtomicOptions& options = AtomicOptions())
{
    if (isFile(path))
        return path;
    std::string part = path + options.suffix;
    return isFile(part) ? part : path;
}

} // namespace Present
