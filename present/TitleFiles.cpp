#include "TitleFiles.h"

#include <mocha/mocha.h>

#include <dirent.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>

namespace Present {

namespace {

const char* const kTitles = "/vol/storage_mlc01/sys/title/00050030/";
constexpr uint32_t kBounce = 64u << 10;

} // namespace

MochaTitleFiles::MochaTitleFiles() = default;

MochaTitleFiles::~MochaTitleFiles()
{
    end();
}

std::string MochaTitleFiles::fullPath(const std::string& path) const
{
    return std::string(kTitles) + path;
}

bool MochaTitleFiles::begin(std::string& why)
{
    end();
    MochaUtilsStatus started = Mocha_InitLibrary();
    if (started != MOCHA_RESULT_SUCCESS) {
        why = "libmocha didn't start (" + std::to_string(static_cast<int>(started)) + ")";
        return false;
    }
    m_mocha = true;
    m_client = static_cast<FSClient*>(memalign(0x40, sizeof(FSClient)));
    m_block = static_cast<FSCmdBlock*>(memalign(0x40, sizeof(FSCmdBlock)));
    m_bounce = static_cast<uint8_t*>(memalign(0x40, kBounce));
    if (!m_client || !m_block || !m_bounce) {
        why = "no memory for the FS client";
        end();
        return false;
    }
    FSInit();
    FSStatus added = FSAddClient(m_client, FS_ERROR_FLAG_ALL);
    if (added != FS_STATUS_OK) {
        why = "FSAddClient " + std::to_string(static_cast<int>(added));
        free(m_client);
        m_client = nullptr;
        end();
        return false;
    }
    MochaUtilsStatus unlocked = Mocha_UnlockFSClient(m_client);
    if (unlocked != MOCHA_RESULT_SUCCESS) {
        why = "Mocha_UnlockFSClient " + std::to_string(static_cast<int>(unlocked));
        end();
        return false;
    }
    return true;
}

int64_t MochaTitleFiles::size(const std::string& path)
{
    if (!m_client)
        return kAssetReadFailed;
    FSInitCmdBlock(m_block);
    FSStat stat;
    memset(&stat, 0, sizeof(stat));
    FSStatus status = FSGetStat(m_client, m_block, fullPath(path).c_str(), &stat, FS_ERROR_FLAG_ALL);
    if (status != FS_STATUS_OK)
        return static_cast<int>(status);
    return static_cast<int64_t>(stat.size);
}

int MochaTitleFiles::read(const std::string& path, size_t cap, std::vector<uint8_t>& out)
{
    out.clear();
    if (!m_client)
        return kAssetReadFailed;
    FSInitCmdBlock(m_block);
    FSFileHandle handle = 0;
    FSStatus status = FSOpenFile(m_client, m_block, fullPath(path).c_str(), "r", &handle, FS_ERROR_FLAG_ALL);
    if (status != FS_STATUS_OK)
        return static_cast<int>(status);
    FSStat stat;
    memset(&stat, 0, sizeof(stat));
    int result = 0;
    status = FSGetStatFile(m_client, m_block, handle, &stat, FS_ERROR_FLAG_ALL);
    if (status != FS_STATUS_OK) {
        result = static_cast<int>(status);
    } else if (stat.size > cap) {
        result = kAssetTooBig;
    } else {
        out.resize(stat.size);
        size_t have = 0;
        // One more call than the size needs, so a file that shrinks or a read that stalls ends.
        for (size_t calls = stat.size / kBounce + 2; have < out.size() && calls; --calls) {
            uint32_t step = static_cast<uint32_t>(std::min<size_t>(out.size() - have, kBounce));
            FSStatus got = FSReadFile(m_client, m_block, m_bounce, 1, step, handle, 0, FS_ERROR_FLAG_ALL);
            if (got <= 0) {
                result = got < 0 ? static_cast<int>(got) : kAssetReadFailed;
                break;
            }
            memcpy(out.data() + have, m_bounce, static_cast<size_t>(got));
            have += static_cast<size_t>(got);
        }
        if (!result && have != out.size())
            result = kAssetReadFailed;
        if (result)
            out.clear();
    }
    FSCloseFile(m_client, m_block, handle, FS_ERROR_FLAG_ALL);
    return result;
}

void MochaTitleFiles::end()
{
    if (m_client) {
        FSDelClient(m_client, FS_ERROR_FLAG_ALL);
        free(m_client);
        m_client = nullptr;
    }
    free(m_block);
    m_block = nullptr;
    free(m_bounce);
    m_bounce = nullptr;
    if (m_mocha) {
        Mocha_DeInitLibrary();
        m_mocha = false;
    }
}

PlainTitleFiles::PlainTitleFiles()
    : StdioAssetFiles(kTitles)
{
}

bool PlainTitleFiles::begin(std::string& why)
{
    DIR* folder = opendir(kTitles);
    if (!folder) {
        why = std::string("plain files can't open ") + kTitles + " (errno " + std::to_string(errno) + ")";
        return false;
    }
    closedir(folder);
    return true;
}

} // namespace Present
