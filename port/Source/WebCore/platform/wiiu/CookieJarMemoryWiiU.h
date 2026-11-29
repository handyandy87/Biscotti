/*
 * The cookie jar kept in memory. CookieJarDB's SQLite runs on ":memory:", and this loads cookie.jar.db
 * into it at start and builds the file's next contents from it. Saves go to libwiiucompat's SD card
 * writer. Needs only SQLite and libwiiucompat, so the Mac test runs it as it is.
 */

#pragma once

#include "SessionHostsWiiU.h"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <sqlite3.h>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <vector>
#include <wiiucompat.h>

namespace WebCore {
namespace CookieJarMemoryWiiU {

// The most a file keeps: WebKit's 80 a domain (searchCookies' MAX_COOKIE_PER_DOMAIN) and RFC 6265's
// 3000 in all. Past either, the least recently set go. Session and expired cookies never get there.
constexpr int perDomain = 80;
constexpr int total = 3000;

// Hosts whose cookies were deleted while the file couldn't be read, so the file's cookies for them
// and their subdomains stay out when it's read later. Past maxHosts every one of the file's cookies
// stays out instead.
struct ClearedHosts {
    static constexpr size_t maxHosts = 64;
    std::vector<std::string> hosts;
    bool all { false };

    void add(std::string_view host)
    {
        if (!host.empty() && host.front() == '.')
            host.remove_prefix(1);
        if (host.empty() || all || drops(host))
            return;
        if (hosts.size() >= maxHosts) {
            hosts.clear();
            all = true;
            return;
        }
        hosts.emplace_back(host);
    }

    bool drops(std::string_view domain) const
    {
        if (all)
            return true;
        for (auto& host : hosts) {
            if (SessionHostsWiiU::covers(host, domain))
                return true;
        }
        return false;
    }

    bool empty() const { return !all && hosts.empty(); }
};

// Copies the cookies a file keeps from one connection's Cookie table into another's, oldest first so
// rowids keep the order. Without replace, a cookie already in to stays as it is. Cookies whose domain
// cleared drops are left out. Returns how many it copied, or -1.
inline int copyKept(sqlite3* from, sqlite3* to, sqlite3_int64 nowMs, bool replace = true, const ClearedHosts* cleared = nullptr)
{
    static const char* select =
        "SELECT name, value, domain, path, expires, size, session, httponly, secure, lastupdated FROM ("
        " SELECT * FROM ("
        "  SELECT *, rowid AS id, row_number() OVER (PARTITION BY domain ORDER BY lastupdated DESC, rowid DESC) AS rank"
        "  FROM Cookie WHERE session = 0 AND expires >= ?1)"
        " WHERE rank <= ?2 ORDER BY lastupdated DESC, id DESC LIMIT ?3)"
        " ORDER BY lastupdated, id";
    const char* insert = replace
        ? "INSERT OR REPLACE INTO Cookie (name, value, domain, path, expires, size, session, httponly, secure, lastupdated)"
          " VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10)"
        : "INSERT OR IGNORE INTO Cookie (name, value, domain, path, expires, size, session, httponly, secure, lastupdated)"
          " VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10)";

    sqlite3_stmt* rows = nullptr;
    sqlite3_stmt* add = nullptr;
    int copied = -1;
    if (sqlite3_prepare_v2(from, select, -1, &rows, nullptr) == SQLITE_OK
        && sqlite3_prepare_v2(to, insert, -1, &add, nullptr) == SQLITE_OK
        && sqlite3_exec(to, "BEGIN", nullptr, nullptr, nullptr) == SQLITE_OK) {
        sqlite3_bind_int64(rows, 1, nowMs);
        sqlite3_bind_int(rows, 2, perDomain);
        sqlite3_bind_int(rows, 3, total);
        copied = 0;
        int step;
        while ((step = sqlite3_step(rows)) == SQLITE_ROW) {
            if (cleared && !cleared->empty()) {
                auto* domain = reinterpret_cast<const char*>(sqlite3_column_text(rows, 2));
                if (cleared->drops(domain ? std::string_view(domain, sqlite3_column_bytes(rows, 2)) : std::string_view()))
                    continue;
            }
            for (int column = 0; column < 10; ++column)
                sqlite3_bind_value(add, column + 1, sqlite3_column_value(rows, column));
            if (sqlite3_step(add) != SQLITE_DONE) {
                copied = -1;
                break;
            }
            sqlite3_reset(add);
            ++copied;
        }
        if (step != SQLITE_DONE)
            copied = -1;
        sqlite3_exec(to, copied < 0 ? "ROLLBACK" : "COMMIT", nullptr, nullptr, nullptr);
    }
    sqlite3_finalize(rows);
    sqlite3_finalize(add);
    return copied;
}

// One number from a query, or fallback.
inline sqlite3_int64 queryNumber(sqlite3* db, const char* sql, sqlite3_int64 fallback = -1)
{
    sqlite3_stmt* statement = nullptr;
    sqlite3_int64 result = fallback;
    if (sqlite3_prepare_v2(db, sql, -1, &statement, nullptr) == SQLITE_OK && sqlite3_step(statement) == SQLITE_ROW)
        result = sqlite3_column_int64(statement, 0);
    sqlite3_finalize(statement);
    return result;
}

enum class FileState { Missing, Read, Unreadable };

// A connection of its own on memory. Sorts and temporary tables stay in memory too.
inline sqlite3* openScratch()
{
    sqlite3* db = nullptr;
    if (sqlite3_open(":memory:", &db) != SQLITE_OK
        || sqlite3_exec(db, "PRAGMA temp_store=MEMORY", nullptr, nullptr, nullptr) != SQLITE_OK) {
        sqlite3_close(db);
        return nullptr;
    }
    return db;
}

// Reads the jar file whole into memory from sqlite3_malloc. Finishes a cut-off save first. A rollback
// journal beside it means SQLite wrote the file last and may have stopped mid-commit, so SQLite opens
// it, rolls that back and hands over the image.
inline FileState readFile(const char* path, unsigned char** image, sqlite3_int64* size)
{
    *image = nullptr;
    *size = 0;
    wiiu_recover_file(path);

    std::string journal = std::string(path) + "-journal";
    struct stat info;
    if (!stat(journal.c_str(), &info)) {
        if (info.st_size) {
            sqlite3* db = nullptr;
            if (sqlite3_open_v2(path, &db, SQLITE_OPEN_READWRITE, nullptr) == SQLITE_OK
                && queryNumber(db, "SELECT count(*) FROM sqlite_master") >= 0)
                *image = sqlite3_serialize(db, "main", size, 0);
            sqlite3_close(db);
            if (!*image)
                return FileState::Unreadable;
        }
        wiiu_writer_remove(journal.c_str());
        if (*image)
            return FileState::Read;
    }

    FILE* file = fopen(path, "rb");
    if (!file)
        return errno == ENOENT ? FileState::Missing : FileState::Unreadable;
    FileState state = FileState::Unreadable;
    if (!fstat(fileno(file), &info)) {
        // A first save puts an empty file down before the real one.
        state = info.st_size ? FileState::Unreadable : FileState::Missing;
        if (info.st_size)
            *image = static_cast<unsigned char*>(sqlite3_malloc64(info.st_size));
        if (*image && fread(*image, 1, info.st_size, file) == static_cast<size_t>(info.st_size)) {
            *size = info.st_size;
            state = FileState::Read;
        } else {
            sqlite3_free(*image);
            *image = nullptr;
        }
    }
    fclose(file);
    return state;
}

// Copies the cookies worth keeping from a file's image into the jar, and frees the image. Without
// replace, the jar's own cookies win over the file's. Cookies cleared drops stay out. Returns how many
// it kept, or -1 when the image isn't a whole cookie database. *found gets how many it held.
inline int loadImage(sqlite3* jar, unsigned char* image, sqlite3_int64 size, sqlite3_int64 nowMs, int* found, bool replace = true,
    const ClearedHosts* cleared = nullptr)
{
    *found = 0;
    sqlite3* file = openScratch();
    if (!file) {
        sqlite3_free(image);
        return -1;
    }
    int kept = -1;
    if (sqlite3_deserialize(file, "main", image, size, size, SQLITE_DESERIALIZE_FREEONCLOSE | SQLITE_DESERIALIZE_READONLY) == SQLITE_OK) {
        sqlite3_stmt* check = nullptr;
        bool whole = sqlite3_prepare_v2(file, "PRAGMA quick_check", -1, &check, nullptr) == SQLITE_OK
            && sqlite3_step(check) == SQLITE_ROW
            && !strcmp(reinterpret_cast<const char*>(sqlite3_column_text(check, 0)), "ok");
        sqlite3_finalize(check);
        if (whole) {
            *found = static_cast<int>(queryNumber(file, "SELECT count(*) FROM Cookie", 0));
            kept = copyKept(file, jar, nowMs, replace, cleared);
        }
    }
    sqlite3_close(file);
    return kept;
}

// The file's next contents: a new database with the jar's schema and user_version and the cookies a
// file keeps. Memory from sqlite3_malloc, or null when SQLite fails. *count gets how many cookies.
inline unsigned char* buildImage(sqlite3* jar, sqlite3_int64 nowMs, sqlite3_int64* size, int* count)
{
    *size = 0;
    *count = 0;
    sqlite3* file = openScratch();
    if (!file)
        return nullptr;
    bool ok = true;
    sqlite3_stmt* schema = nullptr;
    if (sqlite3_prepare_v2(jar, "SELECT sql FROM main.sqlite_master WHERE sql NOT NULL ORDER BY rowid", -1, &schema, nullptr) != SQLITE_OK)
        ok = false;
    while (ok && sqlite3_step(schema) == SQLITE_ROW)
        ok = sqlite3_exec(file, reinterpret_cast<const char*>(sqlite3_column_text(schema, 0)), nullptr, nullptr, nullptr) == SQLITE_OK;
    sqlite3_finalize(schema);

    unsigned char* image = nullptr;
    if (ok) {
        char version[48];
        snprintf(version, sizeof(version), "PRAGMA user_version=%lld", static_cast<long long>(queryNumber(jar, "PRAGMA main.user_version", 0)));
        *count = copyKept(jar, file, nowMs);
        if (*count >= 0 && sqlite3_exec(file, version, nullptr, nullptr, nullptr) == SQLITE_OK)
            image = sqlite3_serialize(file, "main", size, 0);
    }
    sqlite3_close(file);
    return image;
}

inline uint64_t hashImage(const unsigned char* data, sqlite3_int64 size)
{
    uint64_t hash = 14695981039346656037ull;
    for (sqlite3_int64 i = 0; i < size; ++i)
        hash = (hash ^ data[i]) * 1099511628211ull;
    return hash;
}

// The jar's saves on the SD card writer. Outlives the jar, since the writer can still hold a save
// at exit.
struct Saves {
    std::atomic<int> queued { 0 };
    std::atomic<unsigned> lastWriteMs { 0 };
    std::atomic<unsigned> written { 0 };
    std::atomic<unsigned> failed { 0 };
    // Whether the last save the writer ran didn't finish. The jar reads and clears it.
    std::atomic<bool> lastFailed { false };
    // Saves in a row that didn't finish. One that finishes sets it back to 0.
    std::atomic<unsigned> failedInRow { 0 };
};

inline Saves& saves()
{
    static Saves* shared = new Saves;
    return *shared;
}

struct SaveJob {
    std::string path;
    unsigned char* image;
    sqlite3_int64 size;
};

inline void runSave(void* context)
{
    auto* job = static_cast<SaveJob*>(context);
    auto started = std::chrono::steady_clock::now();
    int result = wiiu_save_file(job->path.c_str(), job->image, static_cast<size_t>(job->size));
    auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
    saves().lastWriteMs = static_cast<unsigned>(took.count());
    if (result) {
        ++saves().failed;
        ++saves().failedInRow;
        saves().lastFailed = true;
    } else {
        ++saves().written;
        saves().failedInRow = 0;
        saves().lastFailed = false;
    }
    sqlite3_free(job->image);
    delete job;
    --saves().queued;
}

// Hands image (from sqlite3_malloc) to the SD card writer, which saves it as path whole and frees it.
inline void queueSave(const char* path, unsigned char* image, sqlite3_int64 size)
{
    ++saves().queued;
    wiiu_writer_call(runSave, new SaveJob { path, image, size });
}

// The wait before try number tries + 1 of something on the card that failed tries times in a row: 2 s,
// twice that each time after, and never more than a minute.
constexpr unsigned firstWaitSeconds = 2;
constexpr unsigned longestWaitSeconds = 60;

inline unsigned backoffSeconds(unsigned tries)
{
    unsigned seconds = firstWaitSeconds;
    for (unsigned i = 1; i < tries && seconds < longestWaitSeconds; ++i)
        seconds *= 2;
    return seconds < longestWaitSeconds ? seconds : longestWaitSeconds;
}

// The wait before the jar's contents are built and sealed again after that failed tries times in a
// row, or 0 once it has failed more than maxRebuilds times: then only the next change or the exit
// save tries.
constexpr unsigned maxRebuilds = 8;

inline unsigned rebuildWait(unsigned tries)
{
    return tries && tries <= maxRebuilds ? backoffSeconds(tries) : 0;
}

// A save the writer couldn't finish leaves the file as it was, so the jar saves again, for as long as
// the run lasts. Returns the wait before that save once for each failed save, longer the more failed
// in a row, and 0 otherwise.
inline unsigned retryFailedSave()
{
    if (!saves().lastFailed.exchange(false))
        return 0;
    return backoffSeconds(saves().failedInRow);
}

} // namespace CookieJarMemoryWiiU
} // namespace WebCore
