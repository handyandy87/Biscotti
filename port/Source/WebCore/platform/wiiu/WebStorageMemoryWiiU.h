// Web storage on memory: each origin's ItemTable is a SQLite database on :memory:, loaded once from
// its .localstorage file, and the file gets written whole on the SD card writer after each sync.
// Header only, SQLite and libwiiucompat only, so the Mac test runs the same code.

#pragma once

#include "CookieJarMemoryWiiU.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <sqlite3.h>
#include <string>
#include <sys/stat.h>
#include <unordered_map>
#include <vector>
#include <wiiucompat.h>

namespace WebCore {
namespace WebStorageMemoryWiiU {

// What a save hands the writer: the file's next contents, or no image when the table is empty and
// the file goes.
struct Image {
    std::string path;
    unsigned char* data { nullptr };
    sqlite3_int64 size { 0 };
    // Writes that failed. The image stays the newest for its path until one works, a load reads it
    // over the file, and the writer tries it again.
    unsigned failures { 0 };
    // Set under Saves::lock while the writer has data in hand, so a newer save leaves it alone.
    bool writing { false };
    ~Image() { sqlite3_free(data); }
};

struct Saves {
    std::mutex lock;
    // The newest image for each path that the writer hasn't finished with. A load takes it over the
    // file, and an older job for the same path writes nothing.
    std::unordered_map<std::string, std::shared_ptr<Image>> newest;
    std::atomic<unsigned> queued { 0 };
    std::atomic<unsigned> written { 0 };
    std::atomic<unsigned> removed { 0 };
    std::atomic<unsigned> superseded { 0 };
    std::atomic<unsigned> failed { 0 };
    std::atomic<unsigned> lastWriteMs { 0 };
    // errno of the last failed write, 0 before any.
    std::atomic<int> lastErrno { 0 };
    std::atomic<bool> retryQueued { false };
};

inline Saves& saves()
{
    static Saves* shared = new Saves;
    return *shared;
}

// Final syncs of closing storage areas that the storage thread hasn't finished. The main thread
// counts one up when it hands the thread a final sync, the storage thread down when it's done, so
// the exit waits for them before stopping the writer.
inline std::atomic<int>& finalSyncs()
{
    static std::atomic<int> count { 0 };
    return count;
}

inline void finalSyncStarted() { ++finalSyncs(); }
inline void finalSyncDone() { --finalSyncs(); }
inline int finalSyncsRunning() { return finalSyncs().load(); }

// A failed write is tried again this long after, up to maxTries writes in all.
inline std::atomic<unsigned> retryDelayMs { 3000 };
constexpr unsigned maxTries = 5;

// Makes folder and any of its parents that aren't there.
inline bool makeFolder(const std::string& folder)
{
    if (!mkdir(folder.c_str(), 0777) || errno == EEXIST)
        return true;
    size_t slash = folder.rfind('/');
    if (errno != ENOENT || slash == std::string::npos || !slash)
        return false;
    return makeFolder(folder.substr(0, slash)) && (!mkdir(folder.c_str(), 0777) || errno == EEXIST);
}

// Writes the image, or removes the file for an empty one. A folder that's gone is made again first:
// the StorageTracker takes WebStorage with the last origin, while a page can still save. Returns 0,
// or -1 with errno.
inline int writeImage(const Image& image)
{
    size_t slash = image.path.rfind('/');
    if (slash != std::string::npos && slash) {
        struct stat info;
        std::string folder = image.path.substr(0, slash);
        if (image.data && stat(folder.c_str(), &info))
            makeFolder(folder);
    }
    if (image.data)
        return wiiu_save_file(image.path.c_str(), image.data, static_cast<size_t>(image.size));
    return ::remove(image.path.c_str()) && errno != ENOENT ? -1 : 0;
}

inline void retryFailed(void*);

inline void attempt(const std::shared_ptr<Image>& image)
{
    auto& shared = saves();
    {
        std::lock_guard<std::mutex> locker(shared.lock);
        auto it = shared.newest.find(image->path);
        if (it == shared.newest.end() || it->second != image) {
            ++shared.superseded;
            return;
        }
        image->writing = true;
    }
    bool removal = !image->data;
    auto started = std::chrono::steady_clock::now();
    int result = writeImage(*image);
    int failure = result ? errno : 0;
    auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
    shared.lastWriteMs = static_cast<unsigned>(took.count());
    if (result) {
        ++shared.failed;
        shared.lastErrno = failure;
        bool again;
        {
            std::lock_guard<std::mutex> locker(shared.lock);
            image->writing = false;
            again = ++image->failures < maxTries;
        }
        if (again && !shared.retryQueued.exchange(true))
            wiiu_writer_call_after("storage retry", retryDelayMs, retryFailed, nullptr);
        return;
    }
    if (removal)
        ++shared.removed;
    else
        ++shared.written;
    std::lock_guard<std::mutex> locker(shared.lock);
    image->writing = false;
    auto it = shared.newest.find(image->path);
    if (it != shared.newest.end() && it->second == image)
        shared.newest.erase(it);
}

// Writes again every image whose last write failed and that hasn't used up its tries.
inline void retryFailed(void*)
{
    auto& shared = saves();
    std::vector<std::shared_ptr<Image>> again;
    shared.retryQueued = false;
    {
        std::lock_guard<std::mutex> locker(shared.lock);
        for (auto& entry : shared.newest) {
            if (entry.second->failures && entry.second->failures < maxTries)
                again.push_back(entry.second);
        }
    }
    for (auto& image : again)
        attempt(image);
}

inline void runSave(void* context)
{
    std::shared_ptr<Image> image(std::move(*static_cast<std::shared_ptr<Image>*>(context)));
    delete static_cast<std::shared_ptr<Image>*>(context);
    attempt(image);
}

// Hands the writer path's next contents, data from sqlite3_malloc or null to remove the file. Saves of
// the same path still waiting give way to it, and the one it replaces frees its data unless the writer
// has it in hand.
inline void queueSave(const std::string& path, unsigned char* data, sqlite3_int64 size)
{
    auto image = std::make_shared<Image>();
    image->path = path;
    image->data = data;
    image->size = size;
    {
        std::lock_guard<std::mutex> locker(saves().lock);
        auto& newest = saves().newest[path];
        if (newest && !newest->writing) {
            sqlite3_free(newest->data);
            newest->data = nullptr;
            newest->size = 0;
        }
        newest = image;
    }
    ++saves().queued;
    wiiu_writer_call_as("storage", runSave, new std::shared_ptr<Image>(std::move(image)));
}

// Reads path's database image: the newest one still waiting for the writer, or the file. The file
// path takes CookieJarMemoryWiiU::readFile, which finishes a cut-off save and rolls back a journal.
inline CookieJarMemoryWiiU::FileState readImage(const std::string& path, unsigned char** data, sqlite3_int64* size)
{
    *data = nullptr;
    *size = 0;
    {
        std::lock_guard<std::mutex> locker(saves().lock);
        auto it = saves().newest.find(path);
        if (it != saves().newest.end()) {
            if (!it->second->data)
                return CookieJarMemoryWiiU::FileState::Missing;
            *data = static_cast<unsigned char*>(sqlite3_malloc64(it->second->size));
            if (!*data)
                return CookieJarMemoryWiiU::FileState::Unreadable;
            std::memcpy(*data, it->second->data, static_cast<size_t>(it->second->size));
            *size = it->second->size;
            return CookieJarMemoryWiiU::FileState::Read;
        }
    }
    return CookieJarMemoryWiiU::readFile(path.c_str(), data, size);
}

// Puts image into db's main database, which db then owns and can grow. False when it isn't a whole
// database: db is left as it was and image is freed. The check runs on a scratch connection, since a
// database that failed to read can't be swapped out of db again.
inline bool loadImage(sqlite3* db, unsigned char* data, sqlite3_int64 size)
{
    bool whole = false;
    if (sqlite3* scratch = CookieJarMemoryWiiU::openScratch()) {
        if (sqlite3_deserialize(scratch, "main", data, size, size, SQLITE_DESERIALIZE_READONLY) == SQLITE_OK) {
            sqlite3_stmt* check = nullptr;
            whole = sqlite3_prepare_v2(scratch, "PRAGMA quick_check", -1, &check, nullptr) == SQLITE_OK
                && sqlite3_step(check) == SQLITE_ROW
                && !std::strcmp(reinterpret_cast<const char*>(sqlite3_column_text(check, 0)), "ok");
            sqlite3_finalize(check);
        }
        sqlite3_close(scratch);
    }
    if (!whole) {
        sqlite3_free(data);
        return false;
    }
    return sqlite3_deserialize(db, "main", data, size, size, SQLITE_DESERIALIZE_FREEONCLOSE | SQLITE_DESERIALIZE_RESIZEABLE) == SQLITE_OK;
}

// True when path's newest image failed to write, so the same contents get queued again.
inline bool lastSaveFailed(const std::string& path)
{
    std::lock_guard<std::mutex> locker(saves().lock);
    auto it = saves().newest.find(path);
    return it != saves().newest.end() && it->second->failures;
}

// Queues db's main database as path's contents, or the file's removal when ItemTable is empty. Skips
// an image the same as the last one, by lastHash, unless that one failed to write. Returns the
// image's size, 0 for a removal, -1 when nothing was queued.
inline sqlite3_int64 save(sqlite3* db, const std::string& path, uint64_t& lastHash)
{
    // A count that fails (no memory, a busy or missing table) isn't an empty table.
    sqlite3_int64 items = CookieJarMemoryWiiU::queryNumber(db, "SELECT count(*) FROM ItemTable", -1);
    if (items < 0)
        return -1;
    if (!items) {
        if (!lastHash && !lastSaveFailed(path))
            return -1;
        lastHash = 0;
        queueSave(path, nullptr, 0);
        return 0;
    }
    sqlite3_int64 size = 0;
    unsigned char* data = sqlite3_serialize(db, "main", &size, 0);
    if (!data)
        return -1;
    uint64_t hash = CookieJarMemoryWiiU::hashImage(data, size);
    if (hash == lastHash && !lastSaveFailed(path)) {
        sqlite3_free(data);
        return -1;
    }
    lastHash = hash;
    queueSave(path, data, size);
    return size;
}

} // namespace WebStorageMemoryWiiU
} // namespace WebCore
