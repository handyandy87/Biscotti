/*
 * WTF's AsyncFileHandle for the Wii U, on plain file descriptors. curl's download and disk cache
 * code writes through it from its own thread, so a blocking write doesn't hold up the page.
 * Temporary files go in the folder set for their prefix; there's no /tmp to fall back on.
 */

#include "config.h"
#include <wtf/FileHandle.h>

#include <fcntl.h>
#include <unistd.h>
#include <wtf/FileSystem.h>
#include <wtf/HashMap.h>
#include <wtf/Lock.h>
#include <wtf/NeverDestroyed.h>
#include <wtf/text/CString.h>
#include <wtf/text/MakeString.h>
#include <wtf/text/StringHash.h>

namespace WTF::FileSystemImpl {

static Lock temporaryPathsLock;

static HashMap<String, String>& temporaryPaths() WTF_REQUIRES_LOCK(temporaryPathsLock)
{
    static NeverDestroyed<HashMap<String, String>> paths;
    return paths;
}

void setTemporaryFilePathForPrefix(const char* tmpPath, const String& prefix)
{
    Locker locker { temporaryPathsLock };
    temporaryPaths().set(prefix, String::fromUTF8(tmpPath));
}

String temporaryFilePathForPrefix(const String& prefix)
{
    Locker locker { temporaryPathsLock };
    return temporaryPaths().get(prefix);
}

std::pair<String, AsyncFileHandle> openTemporaryFileAsync(StringView prefix)
{
    auto folder = temporaryFilePathForPrefix(prefix.toString());
    if (folder.isEmpty())
        return { String(), AsyncFileHandle() };

    auto path = makeString(folder, '/', prefix, "XXXXXX"_s).utf8();
    Vector<char> buffer(path.span());
    buffer.append('\0');
    int handle = mkstemp(buffer.mutableSpan().data());
    if (handle < 0)
        return { String(), AsyncFileHandle() };
    return { String::fromUTF8(buffer.span().data()), AsyncFileHandle::adopt(handle) };
}

AsyncFileHandle openFileAsync(const String& path, FileOpenMode mode)
{
    auto fsRep = fileSystemRepresentation(path);
    if (fsRep.isNull())
        return { };

    int flags = O_RDONLY;
    switch (mode) {
    case FileOpenMode::Read:
        break;
    case FileOpenMode::Truncate:
        flags = O_WRONLY | O_CREAT | O_TRUNC;
        break;
    case FileOpenMode::ReadWrite:
        flags = O_RDWR | O_CREAT;
        break;
    }

    int handle = open(fsRep.data(), flags, 0666);
    if (handle < 0)
        return { };
    return AsyncFileHandle::adopt(handle);
}

AsyncFileHandle::AsyncFileHandle()
    : m_handle(invalidPlatformFileHandle)
{
}

AsyncFileHandle::AsyncFileHandle(AsyncFileHandle&& other)
    : m_handle(invalidPlatformFileHandle)
{
    std::swap(m_handle, other.m_handle);
}

AsyncFileHandle& AsyncFileHandle::operator=(AsyncFileHandle&& other)
{
    close();
    std::swap(m_handle, other.m_handle);
    return *this;
}

AsyncFileHandle::~AsyncFileHandle()
{
    close();
}

std::optional<uint64_t> AsyncFileHandle::write(std::span<const uint8_t> data)
{
    if (!isValid())
        return { };
    size_t written = 0;
    while (written < data.size()) {
        auto result = ::write(m_handle, data.data() + written, data.size() - written);
        if (result <= 0)
            return { };
        written += result;
    }
    return written;
}

std::optional<uint64_t> AsyncFileHandle::seek(int64_t offset, FileSeekOrigin origin)
{
    if (!isValid())
        return { };
    int whence = origin == FileSeekOrigin::End ? SEEK_END : origin == FileSeekOrigin::Beginning ? SEEK_SET : SEEK_CUR;
    auto result = lseek(m_handle, offset, whence);
    if (result < 0)
        return { };
    return result;
}

void AsyncFileHandle::close()
{
    if (isValid()) {
        ::close(m_handle);
        m_handle = invalidPlatformFileHandle;
    }
}

} // namespace WTF::FileSystemImpl
