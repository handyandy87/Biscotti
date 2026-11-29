/*
 * The in-memory cookie jar (CookieJarMemoryWiiU.h) on the Mac, with the host's SQLite. Sets, reads,
 * deletes and expires cookies with CookieJarDB's own statements, counts the file calls SQLite makes
 * per search, saves and loads the jar file, and stops a save after each of its file calls in a child
 * that exits right there, then checks the file loads whole with the old cookies or the new.
 */

#include "../../../port/Source/WebCore/platform/wiiu/CookieJarMemoryWiiU.h"

#include <cstdlib>
#include <ctime>
#include <fcntl.h>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

using namespace WebCore::CookieJarMemoryWiiU;

static int failures;

#define CHECK(condition, ...)                                    \
    do {                                                         \
        if (!(condition)) {                                      \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
            fprintf(stderr, __VA_ARGS__);                        \
            fputc('\n', stderr);                                 \
            ++failures;                                          \
        }                                                        \
    } while (0)

// CookieJarDB's schema and statements, as webkitty has them.
static const char* const schema[] = {
    "CREATE TABLE IF NOT EXISTS Cookie ("
    "  name TEXT NOT NULL,"
    "  value TEXT,"
    "  domain TEXT NOT NULL,"
    "  path TEXT NOT NULL,"
    "  expires INTEGER NOT NULL,"
    "  size INTEGER NOT NULL,"
    "  session INTEGER NOT NULL,"
    "  httponly INTEGER NOT NULL DEFAULT 0,"
    "  secure INTEGER NOT NULL DEFAULT 0,"
    "  lastupdated INTEGER NOT NULL DEFAULT CURRENT_TIMESTAMP, "
    "  UNIQUE(name, domain, path));",
    "CREATE INDEX IF NOT EXISTS domain_index ON Cookie(domain);",
    "CREATE INDEX IF NOT EXISTS path_index ON Cookie(path);",
    "PRAGMA user_version=1",
};
static const char* setSQL = "INSERT OR REPLACE INTO Cookie (name, value, domain, path, expires, size, session, httponly, secure) "
                            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?);";
static const char* searchSQL = "SELECT name, value, domain, path, expires, httponly, secure, session FROM Cookie WHERE "
                               "(NOT ((session = 0) AND (expires < ?)))"
                               "AND (httponly = COALESCE(NULLIF(?, -1), httponly)) "
                               "AND (secure = COALESCE(NULLIF(?, -1), secure)) "
                               "AND (session = COALESCE(NULLIF(?, -1), session)) "
                               "AND ((domain = ?) OR (domain GLOB ?)) "
                               "ORDER BY length(path) DESC, lastupdated";
static const char* deleteSQL = "DELETE FROM Cookie WHERE name = ? AND domain = ? AND path = ?;";
static const char* httpOnlySQL = "SELECT name FROM Cookie WHERE (name = ?) AND (domain = ?) AND (path = ?) AND (httponly = 1);";

static sqlite3_int64 nowMs()
{
    return static_cast<sqlite3_int64>(time(nullptr)) * 1000;
}

// The jar the way CookieJarDB opens it on the console.
static sqlite3* openJar()
{
    sqlite3* jar = openScratch();
    for (const char* sql : schema)
        CHECK(sqlite3_exec(jar, sql, nullptr, nullptr, nullptr) == SQLITE_OK, "%s", sqlite3_errmsg(jar));
    return jar;
}

static sqlite3* openFileJar(const char* path)
{
    sqlite3* jar = nullptr;
    sqlite3_open(path, &jar);
    sqlite3_exec(jar, "PRAGMA journal_mode=TRUNCATE", nullptr, nullptr, nullptr);
    for (const char* sql : schema)
        sqlite3_exec(jar, sql, nullptr, nullptr, nullptr);
    return jar;
}

static void setCookie(sqlite3* jar, const char* name, const char* value, const char* domain, sqlite3_int64 expires, bool session = false)
{
    sqlite3_stmt* statement = nullptr;
    sqlite3_prepare_v2(jar, setSQL, -1, &statement, nullptr);
    sqlite3_bind_text(statement, 1, name, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(statement, 2, value, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(statement, 3, domain, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(statement, 4, "/", -1, SQLITE_STATIC);
    sqlite3_bind_int64(statement, 5, session ? 0 : expires);
    sqlite3_bind_int(statement, 6, static_cast<int>(strlen(value)));
    sqlite3_bind_int(statement, 7, session);
    sqlite3_bind_int(statement, 8, 0);
    sqlite3_bind_int(statement, 9, 0);
    CHECK(sqlite3_step(statement) == SQLITE_DONE, "set %s: %s", name, sqlite3_errmsg(jar));
    sqlite3_finalize(statement);
}

static void deleteCookie(sqlite3* jar, const char* name, const char* domain)
{
    sqlite3_stmt* statement = nullptr;
    sqlite3_prepare_v2(jar, deleteSQL, -1, &statement, nullptr);
    sqlite3_bind_text(statement, 1, name, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(statement, 2, domain, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(statement, 3, "/", -1, SQLITE_STATIC);
    CHECK(sqlite3_step(statement) == SQLITE_DONE, "delete %s", name);
    sqlite3_finalize(statement);
}

// "name=value; ..." for host, the way searchCookies picks them.
static std::string search(sqlite3* jar, const char* host, sqlite3_int64 now)
{
    sqlite3_stmt* statement = nullptr;
    CHECK(sqlite3_prepare_v2(jar, searchSQL, -1, &statement, nullptr) == SQLITE_OK, "%s", sqlite3_errmsg(jar));
    sqlite3_bind_int64(statement, 1, now);
    sqlite3_bind_int(statement, 2, -1);
    sqlite3_bind_int(statement, 3, -1);
    sqlite3_bind_int(statement, 4, -1);
    sqlite3_bind_text(statement, 5, host, -1, SQLITE_TRANSIENT);
    std::string glob = std::string("*.") + host;
    sqlite3_bind_text(statement, 6, glob.c_str(), -1, SQLITE_TRANSIENT);
    std::string result;
    while (sqlite3_step(statement) == SQLITE_ROW) {
        if (!result.empty())
            result += "; ";
        result += reinterpret_cast<const char*>(sqlite3_column_text(statement, 0));
        result += "=";
        result += reinterpret_cast<const char*>(sqlite3_column_text(statement, 1));
    }
    sqlite3_finalize(statement);
    sqlite3_stmt* check = nullptr;
    sqlite3_prepare_v2(jar, httpOnlySQL, -1, &check, nullptr);
    sqlite3_bind_text(check, 1, "a", -1, SQLITE_STATIC);
    sqlite3_bind_text(check, 2, host, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(check, 3, "/", -1, SQLITE_STATIC);
    sqlite3_step(check);
    sqlite3_finalize(check);
    return result;
}

// Every file call SQLite's unix VFS makes, counted through its system call table.
static int fileCalls;
static sqlite3_syscall_ptr realCalls[16];
static const char* const countedCalls[] = { "open", "close", "access", "stat", "fstat", "lstat", "ftruncate", "fcntl", "read", "pread", "write", "pwrite", "unlink", "mkdir", "rmdir", "fsync" };

template<int Index, typename Result, typename... Args>
static Result counted(Args... args)
{
    ++fileCalls;
    return reinterpret_cast<Result (*)(Args...)>(realCalls[Index])(args...);
}

static void countFileCalls()
{
    sqlite3_vfs* vfs = sqlite3_vfs_find(nullptr);
    static const sqlite3_syscall_ptr wrappers[] = {
        reinterpret_cast<sqlite3_syscall_ptr>(counted<0, int, const char*, int, int>),
        reinterpret_cast<sqlite3_syscall_ptr>(counted<1, int, int>),
        reinterpret_cast<sqlite3_syscall_ptr>(counted<2, int, const char*, int>),
        reinterpret_cast<sqlite3_syscall_ptr>(counted<3, int, const char*, struct stat*>),
        reinterpret_cast<sqlite3_syscall_ptr>(counted<4, int, int, struct stat*>),
        reinterpret_cast<sqlite3_syscall_ptr>(counted<5, int, const char*, struct stat*>),
        reinterpret_cast<sqlite3_syscall_ptr>(counted<6, int, int, off_t>),
        reinterpret_cast<sqlite3_syscall_ptr>(counted<7, int, int, int, void*>),
        reinterpret_cast<sqlite3_syscall_ptr>(counted<8, ssize_t, int, void*, size_t>),
        reinterpret_cast<sqlite3_syscall_ptr>(counted<9, ssize_t, int, void*, size_t, off_t>),
        reinterpret_cast<sqlite3_syscall_ptr>(counted<10, ssize_t, int, const void*, size_t>),
        reinterpret_cast<sqlite3_syscall_ptr>(counted<11, ssize_t, int, const void*, size_t, off_t>),
        reinterpret_cast<sqlite3_syscall_ptr>(counted<12, int, const char*>),
        reinterpret_cast<sqlite3_syscall_ptr>(counted<13, int, const char*, mode_t>),
        reinterpret_cast<sqlite3_syscall_ptr>(counted<14, int, const char*>),
        reinterpret_cast<sqlite3_syscall_ptr>(counted<15, int, int>),
    };
    int hooked = 0;
    for (int i = 0; i < 16; ++i) {
        realCalls[i] = vfs->xGetSystemCall(vfs, countedCalls[i]);
        if (realCalls[i] && vfs->xSetSystemCall(vfs, countedCalls[i], wrappers[i]) == SQLITE_OK)
            ++hooked;
    }
    CHECK(hooked >= 10, "only %d of SQLite's file calls could be counted", hooked);
}

static char directory[256];

static std::string pathFor(const char* name)
{
    return std::string(directory) + "/" + name;
}

// What a fresh jar holds after loading path.
static std::string loadAndSearch(const std::string& path, const char* host, int* kept = nullptr)
{
    sqlite3* jar = openJar();
    unsigned char* image;
    sqlite3_int64 size;
    FileState state = readFile(path.c_str(), &image, &size);
    int found = 0;
    int count = state == FileState::Read ? loadImage(jar, image, size, nowMs(), &found) : 0;
    if (kept)
        *kept = count;
    std::string result = count < 0 ? "(not whole)" : search(jar, host, nowMs());
    sqlite3_close(jar);
    return result;
}

static void saveJar(sqlite3* jar, const std::string& path)
{
    sqlite3_int64 size;
    int count;
    unsigned char* image = buildImage(jar, nowMs(), &size, &count);
    CHECK(image, "no image");
    CHECK(!wiiu_save_file(path.c_str(), image, size), "save failed");
    sqlite3_free(image);
}

static void testReadsAndWrites()
{
    sqlite3* jar = openJar();
    sqlite3_int64 now = nowMs();
    setCookie(jar, "a", "1", "example.com", now + 3600000);
    setCookie(jar, "b", "2", "example.com", 0, true);
    setCookie(jar, "c", "3", "example.com", now + 1000);
    setCookie(jar, "d", "4", "other.org", now + 3600000);
    CHECK(search(jar, "example.com", now) == "a=1; b=2; c=3", "set: %s", search(jar, "example.com", now).c_str());
    deleteCookie(jar, "a", "example.com");
    CHECK(search(jar, "example.com", now) == "b=2; c=3", "delete: %s", search(jar, "example.com", now).c_str());
    CHECK(search(jar, "example.com", now + 2000) == "b=2", "expire: %s", search(jar, "example.com", now + 2000).c_str());
    setCookie(jar, "a", "5", "example.com", now + 3600000);
    setCookie(jar, "a", "6", "example.com", now + 3600000);
    CHECK(search(jar, "example.com", now) == "b=2; c=3; a=6" || search(jar, "example.com", now) == "a=6; b=2; c=3", "replace: %s", search(jar, "example.com", now).c_str());

    // The saved file keeps a, c and d. b is a session cookie and goes.
    auto path = pathFor("cookie.jar.db");
    saveJar(jar, path);
    int kept = 0;
    CHECK(loadAndSearch(path, "example.com", &kept) == "c=3; a=6", "after load: %s", loadAndSearch(path, "example.com").c_str());
    CHECK(kept == 3, "kept %d, want 3", kept);

    // Expired by the time of the save: never written.
    sqlite3_int64 size;
    int count;
    unsigned char* image = buildImage(jar, now + 2000, &size, &count);
    CHECK(count == 2, "a save after c expired holds %d, want 2", count);
    sqlite3_free(image);
    sqlite3_close(jar);
}

static void testSearchMakesNoFileCalls()
{
    auto path = pathFor("calls.db");
    sqlite3* fileJar = openFileJar(path.c_str());
    char name[32], domain[32];
    for (int i = 0; i < 200; ++i) {
        snprintf(name, sizeof(name), "n%d", i);
        if (i % 4)
            snprintf(domain, sizeof(domain), "d%d.example.com", i % 4);
        else
            snprintf(domain, sizeof(domain), "www.example.com");
        setCookie(fileJar, name, "value", domain, nowMs() + 3600000);
    }
    sqlite3_close(fileJar);

    // The jar as #373 left it: SQLite on the file.
    fileJar = openFileJar(path.c_str());
    fileCalls = 0;
    for (int i = 0; i < 100; ++i)
        search(fileJar, "www.example.com", nowMs());
    int fileJarCalls = fileCalls;
    sqlite3_close(fileJar);

    std::string loaded;
    fileCalls = 0;
    int kept = 0;
    {
        sqlite3* jar = openJar();
        unsigned char* image;
        sqlite3_int64 size;
        int found = 0;
        CHECK(readFile(path.c_str(), &image, &size) == FileState::Read, "read");
        kept = loadImage(jar, image, size, nowMs(), &found);
        int loadCalls = fileCalls;
        fileCalls = 0;
        for (int i = 0; i < 100; ++i)
            loaded = search(jar, "www.example.com", nowMs());
        int searchCalls = fileCalls;
        fileCalls = 0;
        for (int i = 0; i < 50; ++i) {
            snprintf(name, sizeof(name), "m%d", i);
            setCookie(jar, name, "v", "example.com", nowMs() + 3600000);
            deleteCookie(jar, name, "example.com");
        }
        setCookie(jar, "s", "v", "example.com", 0, true);
        sqlite3_exec(jar, "DELETE FROM Cookie WHERE session = 0 AND expires < 0", nullptr, nullptr, nullptr);
        int writeCalls = fileCalls;
        fileCalls = 0;
        sqlite3_int64 size2;
        int count;
        unsigned char* image2 = buildImage(jar, nowMs(), &size2, &count);
        int buildCalls = fileCalls;
        sqlite3_free(image2);
        printf("file calls: file jar %.1f per search; memory jar load %d, %d for 100 searches, %d for 101 sets and 50 deletes, %d for a save image\n",
            fileJarCalls / 100.0, loadCalls, searchCalls, writeCalls, buildCalls);
        CHECK(fileJarCalls > 0, "the counter saw nothing from the file jar");
        CHECK(!searchCalls, "%d file calls in 100 searches", searchCalls);
        CHECK(!writeCalls, "%d file calls in sets and deletes", writeCalls);
        CHECK(!buildCalls, "%d file calls building the image", buildCalls);
        sqlite3_close(jar);
    }
    CHECK(kept == 200, "kept %d of 200", kept);
    CHECK(!loaded.empty(), "nothing found after load");
}

static void testCaps()
{
    sqlite3* jar = openJar();
    char name[32], domain[32];
    sqlite3_exec(jar, "BEGIN", nullptr, nullptr, nullptr);
    for (int i = 0; i < 100; ++i) {
        snprintf(name, sizeof(name), "n%03d", i);
        setCookie(jar, name, "v", "big.example", nowMs() + 3600000);
    }
    for (int i = 0; i < 3100; ++i) {
        snprintf(name, sizeof(name), "n%d", i);
        snprintf(domain, sizeof(domain), "d%d.example", i / 50);
        setCookie(jar, name, "v", domain, nowMs() + 3600000);
    }
    sqlite3_exec(jar, "COMMIT", nullptr, nullptr, nullptr);
    sqlite3_int64 size;
    int count;
    unsigned char* image = buildImage(jar, nowMs(), &size, &count);
    CHECK(count == total, "image holds %d, want %d", count, total);
    printf("caps: %d a domain, %d in all, a full jar's file is %lld KiB\n", perDomain, total, static_cast<long long>(size / 1024));
    sqlite3* loaded = openJar();
    int found = 0;
    int kept = loadImage(loaded, image, size, nowMs(), &found);
    CHECK(kept == total && found == total, "load kept %d of %d", kept, found);
    sqlite3_int64 big = queryNumber(loaded, "SELECT count(*) FROM Cookie WHERE domain = 'big.example'");
    // big.example went in first, so it's the oldest: the total cap takes it whole.
    CHECK(big == 0, "big.example kept %lld", static_cast<long long>(big));
    sqlite3_int64 newest = queryNumber(loaded, "SELECT count(*) FROM Cookie WHERE name = 'n3099'");
    CHECK(newest == 1, "newest cookie dropped");
    sqlite3_close(loaded);

    // The per-domain cap alone.
    sqlite3_exec(jar, "DELETE FROM Cookie WHERE domain != 'big.example'", nullptr, nullptr, nullptr);
    image = buildImage(jar, nowMs(), &size, &count);
    CHECK(count == perDomain, "one domain's image holds %d, want %d", count, perDomain);
    sqlite3_free(image);
    sqlite3_close(jar);
}

static int stepsLeft;

static void stopHere()
{
    if (!stepsLeft--)
        _exit(3);
}

// Saves jar's image in a child that stops after steps file calls, through the writer thread when
// threaded. Returns 1 when the save finished first.
static int saveStoppingAfter(sqlite3* jar, const std::string& path, int steps, bool threaded)
{
    sqlite3_int64 size;
    int count;
    unsigned char* image = buildImage(jar, nowMs(), &size, &count);
    pid_t child = fork();
    if (!child) {
        stepsLeft = steps;
        wiiu_save_file_step_hook(stopHere);
        if (threaded) {
            wiiu_writer_start();
            queueSave(path.c_str(), image, size);
            wiiu_writer_flush();
            _exit(saves().failed ? 1 : 0);
        }
        _exit(wiiu_save_file(path.c_str(), image, size) ? 1 : 0);
    }
    sqlite3_free(image);
    int status = 0;
    waitpid(child, &status, 0);
    int code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    CHECK(code == 0 || code == 3, "save failed with %d at step %d", code, steps);
    return code == 0;
}

// Every stop point, with an old file there or not. After recovery the jar loads whole, with the old
// cookies or the new.
static void testInterruptedSaves(bool withOld, bool threaded)
{
    auto path = pathFor("stop.db");
    unlink(path.c_str());
    unlink((path + ".new").c_str());
    sqlite3* jar = openJar();
    std::string old;
    if (withOld) {
        setCookie(jar, "old", "1", "example.com", nowMs() + 3600000);
        saveJar(jar, path);
        old = "old=1";
    }
    setCookie(jar, "new", "2", "example.com", nowMs() + 3600000);
    std::string updated = withOld ? "old=1; new=2" : "new=2";
    int stops = 0;
    for (int steps = 0; steps < 40; ++steps) {
        // Put the old file back for each run.
        if (withOld) {
            sqlite3* back = openJar();
            setCookie(back, "old", "1", "example.com", nowMs() + 3600000);
            saveJar(back, path);
            sqlite3_close(back);
        } else {
            unlink(path.c_str());
        }
        unlink((path + ".new").c_str());
        bool finished = saveStoppingAfter(jar, path, steps, threaded);
        std::string seen = loadAndSearch(path, "example.com");
        CHECK(seen == updated || seen == old, "stopped after %d calls: %s", steps, seen.c_str());
        if (finished) {
            CHECK(seen == updated, "finished save loads %s", seen.c_str());
            break;
        }
        ++stops;
    }
    printf("stops: %d %s, %s\n", stops, withOld ? "over an old file" : "with no file", threaded ? "on the writer" : "direct");
    CHECK(stops >= 4, "only %d stop points", stops);
    sqlite3_close(jar);
}

// A jar SQLite was writing when it stopped: its rollback journal is still there. Loading it has to
// roll that back, not read the half-written file.
static void testHotJournal()
{
    auto path = pathFor("hot.db");
    sqlite3* file = openFileJar(path.c_str());
    sqlite3_exec(file, "PRAGMA journal_mode=DELETE", nullptr, nullptr, nullptr);
    char name[32], domain[32];
    std::string big(2000, 'x');
    for (int i = 0; i < 200; ++i) {
        snprintf(name, sizeof(name), "n%d", i);
        snprintf(domain, sizeof(domain), "d%d.example.com", i % 4);
        setCookie(file, name, big.c_str(), domain, nowMs() + 3600000);
    }
    sqlite3_close(file);

    pid_t child = fork();
    if (!child) {
        sqlite3* jar = nullptr;
        sqlite3_open(path.c_str(), &jar);
        sqlite3_exec(jar, "PRAGMA journal_mode=DELETE; PRAGMA cache_size=2; BEGIN; UPDATE Cookie SET value = 'torn';", nullptr, nullptr, nullptr);
        _exit(0);
    }
    int status = 0;
    waitpid(child, &status, 0);
    struct stat info;
    bool hot = !stat((path + "-journal").c_str(), &info) && info.st_size > 0;
    CHECK(hot, "no hot journal to test with");

    sqlite3* jar = openJar();
    unsigned char* image;
    sqlite3_int64 size;
    int found = 0;
    CHECK(readFile(path.c_str(), &image, &size) == FileState::Read, "hot journal: not read");
    int kept = loadImage(jar, image, size, nowMs(), &found);
    sqlite3_int64 torn = queryNumber(jar, "SELECT count(*) FROM Cookie WHERE value = 'torn'");
    CHECK(kept == 200 && !torn, "hot journal: kept %d, %lld torn", kept, static_cast<long long>(torn));
    sqlite3_close(jar);
    wiiu_writer_flush();
    CHECK(stat((path + "-journal").c_str(), &info), "journal left behind");
}

static void testNotWhole()
{
    auto path = pathFor("junk.db");
    FILE* junk = fopen(path.c_str(), "wb");
    fputs("SQLite format 3 but not really", junk);
    fclose(junk);
    int kept = 0;
    CHECK(loadAndSearch(path, "example.com", &kept) == "(not whole)" && kept < 0, "junk loaded");
    CHECK(loadAndSearch(pathFor("missing.db"), "example.com", &kept).empty() && !kept, "missing file");

    // An empty file is what a first save puts down before the real one.
    junk = fopen(path.c_str(), "wb");
    fclose(junk);
    unsigned char* image;
    sqlite3_int64 size;
    CHECK(readFile(path.c_str(), &image, &size) == FileState::Missing, "empty file");
}

static void testQueuedSaves()
{
    wiiu_writer_start();
    sqlite3* jar = openJar();
    auto path = pathFor("queued.db");
    for (int i = 0; i < 3; ++i) {
        char value[8];
        snprintf(value, sizeof(value), "%d", i);
        setCookie(jar, "q", value, "example.com", nowMs() + 3600000);
        sqlite3_int64 size;
        int count;
        queueSave(path.c_str(), buildImage(jar, nowMs(), &size, &count), size);
    }
    CHECK(saves().queued >= 0, "queued count");
    wiiu_writer_flush();
    CHECK(!saves().queued, "%d still queued after a flush", saves().queued.load());
    CHECK(saves().written == 3 && !saves().failed, "written %u failed %u", saves().written.load(), saves().failed.load());
    CHECK(loadAndSearch(path, "example.com") == "q=2", "last save wins: %s", loadAndSearch(path, "example.com").c_str());
    sqlite3_close(jar);
    wiiu_writer_stop();
}

// A save the writer can't finish is seen by the jar once, with a wait that grows from 2 s to a minute
// the more fail in a row, and one that works starts the count over.
static void testFailedSaves()
{
    wiiu_writer_start();
    sqlite3* jar = openJar();
    setCookie(jar, "f", "1", "example.com", nowMs() + 3600000);
    auto bad = pathFor("no-such-folder/cookie.jar.db");
    auto good = pathFor("retry.db");
    unsigned failedBefore = saves().failed;
    unsigned writtenBefore = saves().written;
    CHECK(!retryFailedSave(), "nothing failed yet");
    const unsigned waits[] = { 2, 4, 8, 16, 32, 60, 60, 60 };
    for (unsigned round = 0; round < 8; ++round) {
        sqlite3_int64 size;
        int count;
        queueSave(bad.c_str(), buildImage(jar, nowMs(), &size, &count), size);
        wiiu_writer_flush();
        CHECK(saves().lastFailed && saves().failedInRow == round + 1, "round %u: the failed save is noted", round);
        unsigned wait = retryFailedSave();
        CHECK(wait == waits[round], "round %u: waits %u s, not %u", round, wait, waits[round]);
        CHECK(!retryFailedSave(), "round %u: a failure is reported once", round);
    }
    CHECK(saves().failed - failedBefore == 8 && saves().written == writtenBefore, "failed %u written %u",
        saves().failed - failedBefore, saves().written - writtenBefore);

    sqlite3_int64 size;
    int count;
    queueSave(good.c_str(), buildImage(jar, nowMs(), &size, &count), size);
    wiiu_writer_flush();
    CHECK(!saves().lastFailed && !saves().failedInRow && !retryFailedSave(), "a save that works clears the failure");
    CHECK(loadAndSearch(good, "example.com") == "f=1", "and has the cookie: %s", loadAndSearch(good, "example.com").c_str());
    queueSave(bad.c_str(), buildImage(jar, nowMs(), &size, &count), size);
    wiiu_writer_flush();
    CHECK(retryFailedSave() == 2, "and the next failure waits 2 s again");
    sqlite3_close(jar);
    wiiu_writer_stop();
}

// A file read late, after this run set cookies: the file's join the jar, and the jar's win where both
// have one.
static void testLateRead()
{
    sqlite3* jar = openJar();
    setCookie(jar, "a", "file", "example.com", nowMs() + 3600000);
    setCookie(jar, "b", "file", "example.com", nowMs() + 3600000);
    auto path = pathFor("late.db");
    saveJar(jar, path);
    sqlite3_close(jar);

    jar = openJar();
    setCookie(jar, "a", "run", "example.com", nowMs() + 3600000);
    unsigned char* image;
    sqlite3_int64 size;
    CHECK(readFile(path.c_str(), &image, &size) == FileState::Read, "late file read");
    int found = 0;
    int kept = loadImage(jar, image, size, nowMs(), &found, false);
    CHECK(found == 2 && kept == 2, "found %d kept %d", found, kept);
    CHECK(queryNumber(jar, "SELECT count(*) FROM Cookie") == 2, "two cookies after the late read");
    sqlite3_stmt* value = nullptr;
    std::string a;
    if (sqlite3_prepare_v2(jar, "SELECT value FROM Cookie WHERE name = 'a'", -1, &value, nullptr) == SQLITE_OK && sqlite3_step(value) == SQLITE_ROW)
        a = reinterpret_cast<const char*>(sqlite3_column_text(value, 0));
    sqlite3_finalize(value);
    CHECK(a == "run", "this run's cookie wins: %s", a.c_str());
    sqlite3_close(jar);
}

// A file read late after hosts were cleared: their cookies, subdomains too, stay out, this run's
// stay in, and too many cleared names drop all of the file's.
static void testClearedHosts()
{
    sqlite3* jar = openJar();
    setCookie(jar, "a", "file", ".reddit.com", nowMs() + 3600000);
    setCookie(jar, "b", "file", "www.reddit.com", nowMs() + 3600000);
    setCookie(jar, "c", "file", "notreddit.com", nowMs() + 3600000);
    setCookie(jar, "d", "file", "example.org", nowMs() + 3600000);
    auto path = pathFor("cleared.db");
    saveJar(jar, path);
    sqlite3_close(jar);

    jar = openJar();
    setCookie(jar, "e", "run", "reddit.com", nowMs() + 3600000);
    ClearedHosts cleared;
    cleared.add("REDDIT.com");
    cleared.add(".www.reddit.com");
    CHECK(cleared.hosts.size() == 1, "a subdomain of a cleared name adds nothing: %zu", cleared.hosts.size());
    unsigned char* image;
    sqlite3_int64 size;
    CHECK(readFile(path.c_str(), &image, &size) == FileState::Read, "cleared file read");
    int found = 0;
    int kept = loadImage(jar, image, size, nowMs(), &found, false, &cleared);
    CHECK(found == 4 && kept == 2, "found %d kept %d", found, kept);
    CHECK(queryNumber(jar, "SELECT count(*) FROM Cookie WHERE domain LIKE '%reddit.com' AND domain <> 'notreddit.com' AND value = 'file'", -1) == 0,
        "no reddit.com cookie from the file");
    CHECK(queryNumber(jar, "SELECT count(*) FROM Cookie WHERE value = 'run'", -1) == 1, "this run's reddit.com cookie stays");
    CHECK(queryNumber(jar, "SELECT count(*) FROM Cookie", -1) == 3, "notreddit.com and example.org stay");
    sqlite3_close(jar);

    ClearedHosts many;
    for (size_t i = 0; i <= ClearedHosts::maxHosts; ++i)
        many.add("host" + std::to_string(i) + ".example");
    CHECK(many.all && many.hosts.empty() && many.drops("anything.example"), "past the cap every cookie stays out");
    CHECK(ClearedHosts().empty() && !ClearedHosts().drops("example.org"), "nothing cleared drops nothing");
}

// A jar whose contents couldn't be built or sealed stays changed and tries again, a bounded number of
// times. patch is webkitty.patch, whose CookieJarDB::save has to keep m_changed until both worked,
// and whose host deletes while the file is unread have to reach readAgain.
static void testRebuilds(const char* patch)
{
    CHECK(rebuildWait(0) == 0, "no failures, no wait");
    CHECK(rebuildWait(1) == 2 && rebuildWait(2) == 4, "waits double: %u %u", rebuildWait(1), rebuildWait(2));
    CHECK(rebuildWait(maxRebuilds) == 60, "the last try waits a minute: %u", rebuildWait(maxRebuilds));
    CHECK(rebuildWait(maxRebuilds + 1) == 0, "then it stops trying on a timer");

    std::string source;
    if (FILE* file = patch ? fopen(patch, "rb") : nullptr) {
        char buffer[65536];
        size_t got;
        while ((got = fread(buffer, 1, sizeof(buffer), file)) > 0)
            source.append(buffer, got);
        fclose(file);
    }
    size_t start = source.find("+void CookieJarDB::save(bool atExit)");
    size_t end = source.find("+void CookieJarDB::readAgain()", start);
    CHECK(start != std::string::npos && end != std::string::npos, "CookieJarDB::save in %s", patch ? patch : "(no patch given)");
    if (start == std::string::npos || end == std::string::npos)
        return;
    std::string save = source.substr(start, end - start);
    size_t built = save.find("buildImage(");
    size_t cleared = save.find("m_changed = false;");
    size_t firstFailure = save.find("if (!image)", built);
    CHECK(built != std::string::npos && cleared > firstFailure, "m_changed is cleared only after the contents were built");
    size_t retries = 0;
    for (size_t at = save.find("tryAgainLater();"); at != std::string::npos; at = save.find("tryAgainLater();", at + 1))
        ++retries;
    CHECK(retries == 2, "a failed build and a failed seal both try again: %zu", retries);

    size_t hostDelete = source.find("CookieJarDB::deleteCookiesForHostname(");
    size_t deleteAll = source.find("CookieJarDB::deleteAllCookies()", hostDelete);
    CHECK(hostDelete != std::string::npos && deleteAll != std::string::npos
            && source.substr(hostDelete, deleteAll - hostDelete).find("m_clearedHosts.append(hostname)") != std::string::npos,
        "a host deleted while the file is unread is kept");
    size_t readAgain = source.find("+void CookieJarDB::readAgain()");
    size_t logStats = source.find("+void CookieJarDB::logStats()", readAgain);
    CHECK(readAgain != std::string::npos && logStats != std::string::npos
            && source.substr(readAgain, logStats - readAgain).find("&found, false, &cleared)") != std::string::npos,
        "readAgain leaves the cleared hosts' cookies out");
}

int main(int argc, char** argv)
{
    snprintf(directory, sizeof(directory), "/tmp/cookiejar-test-%d", getpid());
    if (const char* tmp = getenv("TMPDIR"))
        snprintf(directory, sizeof(directory), "%s/cookiejar-test-%d", tmp, getpid());
    mkdir(directory, 0755);

    countFileCalls();
    testReadsAndWrites();
    testSearchMakesNoFileCalls();
    testCaps();
    testNotWhole();
    testHotJournal();
    testInterruptedSaves(false, false);
    testInterruptedSaves(true, false);
    testInterruptedSaves(false, true);
    testInterruptedSaves(true, true);
    testQueuedSaves();
    testFailedSaves();
    testLateRead();
    testClearedHosts();
    testRebuilds(argc > 1 ? argv[1] : nullptr);

    std::string clean = std::string("rm -rf '") + directory + "'";
    if (system(clean.c_str()))
        fprintf(stderr, "couldn't remove %s\n", directory);
    if (failures) {
        fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    printf("cookiejar-test: all passed\n");
    return 0;
}
