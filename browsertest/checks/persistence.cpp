// What keeps a page's data on the SD card, from the bottom up: the card's file calls where SQLite
// leans on POSIX, SQLite straight on the card the way WebCore opens a database here, whether a
// page's localStorage reaches its database file and deleteSiteData takes it off, an IndexedDB record
// across a reload and from one run to the next, and a cookie from one run to the next.

#include "browsertest.h"
#include "driver.h"

#include "BiscottiBrowsing.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <sqlite3.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <wiiucompat.h>

namespace browsertest {

namespace {

// Beside the engine's data folder, so the probes never touch the engine's own files.
const char* const kProbeDir = "/vol/external01/wiiu/browsertest/probe";
const char* const kLocalStorageFile = "/vol/external01/wiiu/browsertest/data/WebStorage/file__0.localstorage";
const char* const kCookieJarFile = "/vol/external01/wiiu/browsertest/data/cookie.jar.db";
// The value the last run gave its cookie, so the next run knows what to look for.
const char* const kCookieStampFile = "/vol/external01/wiiu/browsertest/probe/cookie-stamp.txt";
// The same for the IndexedDB record.
const char* const kIndexedDBStampFile = "/vol/external01/wiiu/browsertest/probe/indexeddb-stamp.txt";

std::string errnoText(int value)
{
    return std::to_string(value) + " " + strerror(value);
}

// fstat's size before a sync, a read at a file's end and a seek past it, which POSIX allows and
// SQLite does when it syncs a journal.
void fileCalls()
{
    beginTest("fileio");
    mkdir(kProbeDir, 0777);
    std::string path = std::string(kProbeDir) + "/fileio.bin";
    unlink(path.c_str());
    int fd = open(path.c_str(), O_RDWR | O_CREAT, 0666);
    if (!expect(fd >= 0, "a new file opens to read and write", errnoText(errno)))
        return;
    char block[100];
    memset(block, 'S', sizeof(block));
    ssize_t wrote = write(fd, block, sizeof(block));
    struct stat info;
    bool stated = !fstat(fd, &info);
    expect(wrote == 100 && stated && info.st_size == 100, "fstat has its size before a sync",
        std::to_string(wrote) + " written, size " + (stated ? std::to_string(static_cast<long long>(info.st_size)) : "unknown"));
    errno = 0;
    off_t atEnd = lseek(fd, 100, SEEK_SET);
    char byte;
    ssize_t readAtEnd = read(fd, &byte, 1);
    expect(atEnd == 100 && !readAtEnd, "a read at its end gives nothing",
        std::to_string(static_cast<long long>(atEnd)) + ", " + std::to_string(readAtEnd) + ", errno " + errnoText(errno));
    errno = 0;
    off_t past = lseek(fd, 200, SEEK_SET);
    int seekErrno = errno;
    ssize_t readPast = past == 200 ? read(fd, &byte, 1) : -1;
    expect(past == 200 && !readPast, "a seek past its end, and a read there gives nothing",
        std::to_string(static_cast<long long>(past)) + ", errno " + errnoText(seekErrno) + ", then " + std::to_string(readPast));
    close(fd);
    unlink(path.c_str());
}

// A file of n bytes of 'S', open to read and write, or -1.
int filledFile(const std::string& path, size_t n)
{
    unlink(path.c_str());
    int fd = open(path.c_str(), O_RDWR | O_CREAT, 0666);
    if (fd < 0)
        return -1;
    std::string block(n, 'S');
    if (write(fd, block.data(), n) != static_cast<ssize_t>(n)) {
        close(fd);
        return -1;
    }
    return fd;
}

off_t fileSize(int fd)
{
    struct stat info;
    return fstat(fd, &info) ? -1 : info.st_size;
}

// Whether bytes [from, to) of the file read back as zeros.
bool zeros(int fd, off_t from, off_t to)
{
    std::string buffer(static_cast<size_t>(to - from), 'x');
    if (lseek(fd, from, SEEK_SET) != from || read(fd, buffer.data(), buffer.size()) != static_cast<ssize_t>(buffer.size()))
        return false;
    return buffer.find_first_not_of('\0') == std::string::npos;
}

// What SQLite and the compat layer's seek past the end count on: a write past the end fills the gap
// with zeros, ftruncate grows a file with zeros and leaves the position where it was, and a seek to
// exactly the end lands there.
void fileGaps()
{
    beginTest("filegaps");
    mkdir(kProbeDir, 0777);
    std::string path = std::string(kProbeDir) + "/gaps.bin";

    int fd = filledFile(path, 100);
    if (!expect(fd >= 0, "a 100-byte file", errnoText(errno)))
        return;
    bool wrote = lseek(fd, 200, SEEK_SET) == 200 && write(fd, "G", 1) == 1;
    off_t size = fileSize(fd);
    expect(wrote && size == 201 && zeros(fd, 100, 200), "a byte written at 200 makes it 201 bytes with 100-199 zero",
        std::string(wrote ? "written" : "not written") + ", size " + std::to_string(static_cast<long long>(size)));
    close(fd);

    fd = filledFile(path, 100);
    bool truncated = fd >= 0 && lseek(fd, 50, SEEK_SET) == 50 && !ftruncate(fd, 300);
    off_t position = fd >= 0 ? lseek(fd, 0, SEEK_CUR) : -1;
    size = fd >= 0 ? fileSize(fd) : -1;
    expect(truncated && size == 300 && position == 50 && zeros(fd, 100, 300), "ftruncate to 300 grows it with zeros and leaves the position at 50",
        std::string(truncated ? "truncated" : "not truncated") + ", size " + std::to_string(static_cast<long long>(size)) + ", position " + std::to_string(static_cast<long long>(position)));
    if (fd >= 0)
        close(fd);

    fd = filledFile(path, 100);
    truncated = fd >= 0 && lseek(fd, 80, SEEK_SET) == 80 && !ftruncate(fd, 40) && write(fd, "G", 1) == 1;
    size = fd >= 0 ? fileSize(fd) : -1;
    expect(truncated && size == 81 && zeros(fd, 40, 80), "ftruncate to 40 at position 80, then a write, makes it 81 bytes with 40-79 zero",
        std::string(truncated ? "done" : "failed") + ", size " + std::to_string(static_cast<long long>(size)));
    if (fd >= 0)
        close(fd);

    fd = filledFile(path, 100);
    off_t start = fd >= 0 ? lseek(fd, 0, SEEK_SET) : -1;
    off_t end = fd >= 0 ? lseek(fd, 100, SEEK_SET) : -1;
    expect(start == 0 && end == 100, "a seek from the start to exactly the end lands there", std::to_string(static_cast<long long>(end)));
    if (fd >= 0)
        close(fd);
    unlink(path.c_str());
}

// Runs sql, and says how it went: SQLite's result, then for a failure its extended code, the
// errno of the file call that failed and SQLite's message.
std::string runSQL(sqlite3* database, const std::string& sql)
{
    char* message = nullptr;
    int result = sqlite3_exec(database, sql.c_str(), nullptr, nullptr, &message);
    std::string text = std::to_string(result);
    if (result != SQLITE_OK) {
        text += " (" + std::to_string(sqlite3_extended_errcode(database)) + ", errno " + std::to_string(sqlite3_system_errno(database))
            + ", " + (message ? message : "") + ")";
    }
    sqlite3_free(message);
    return text;
}

// The first row of a one-column query, or empty.
std::string firstValue(const std::string& path, const std::string& sql)
{
    sqlite3* database = nullptr;
    std::string value;
    if (sqlite3_open_v2(path.c_str(), &database, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK) {
        sqlite3_stmt* statement = nullptr;
        if (sqlite3_prepare_v2(database, sql.c_str(), -1, &statement, nullptr) == SQLITE_OK && sqlite3_step(statement) == SQLITE_ROW) {
            if (auto* text = sqlite3_column_text(statement, 0))
                value = reinterpret_cast<const char*>(text);
        }
        sqlite3_finalize(statement);
    }
    sqlite3_close(database);
    return value;
}

// A new database on the card, opened the way WebCore opens one here: temp store in memory, the
// TRUNCATE journal, then synchronous as given. Then a table, a row, and the row read back after
// closing.
void sqliteOnCard(const std::string& name, const char* file, const char* synchronous)
{
    std::string path = std::string(kProbeDir) + "/" + file;
    unlink(path.c_str());
    unlink((path + "-journal").c_str());
    sqlite3* database = nullptr;
    int opened = sqlite3_open_v2(path.c_str(), &database, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
    if (!expect(opened == SQLITE_OK, name + ": opens", std::to_string(opened))) {
        sqlite3_close(database);
        return;
    }
    runSQL(database, "PRAGMA temp_store = MEMORY");
    runSQL(database, "PRAGMA journal_mode = TRUNCATE");
    runSQL(database, std::string("PRAGMA synchronous = ") + synchronous);
    auto create = runSQL(database, "CREATE TABLE kept (value TEXT)");
    expect(create == "0", name + ": creates a table", create);
    auto insert = runSQL(database, "INSERT INTO kept VALUES ('biscottiweb')");
    expect(insert == "0", name + ": adds a row", insert);
    sqlite3_close(database);
    auto value = firstValue(path, "SELECT value FROM kept");
    expect(value == "biscottiweb", name + ": reads it back after closing", value);
}

void sqliteChecks()
{
    beginTest("sqlite");
    mkdir(kProbeDir, 0777);
    sqliteOnCard("synchronous full", "full.db", "FULL");
    sqliteOnCard("synchronous off", "off.db", "OFF");
}

// What SQLite's hex() gives for a localStorage value: WebCore keeps one as UTF-16 in the console's
// byte order.
std::string storedHex(const std::string& text)
{
    std::string hex;
    for (unsigned char character : text) {
        char16_t unit = character;
        const auto* bytes = reinterpret_cast<const unsigned char*>(&unit);
        for (size_t i = 0; i < sizeof(unit); ++i) {
            char digits[3];
            snprintf(digits, sizeof(digits), "%02X", bytes[i]);
            hex += digits;
        }
    }
    return hex;
}

// WebCore answers a page's localStorage from memory within a run, so only the file shows whether
// the value outlasts the app. WebKit's storage thread writes it a second or more after the page sets
// it, with its own file calls, not the SD card writer's. The value is this run's time, so a row an
// earlier run left can't pass. Then deleteSiteData, with the database open, has to take it off the
// card, where the next run would read it back.
void localStorageFile()
{
    beginTest("localstoragefile");
    const std::string query = "SELECT hex(value) FROM ItemTable WHERE key = 'biscottiweb'";
    TestView test;
    test.driver.load(testURL("storage.html"));
    auto stamp = std::to_string(static_cast<long long>(time(nullptr)));
    std::string rest;
    test.driver.run("store('" + stamp + "')", "stored now ", rest);
    expect(rest == stamp, "the page stores this run's value", rest);
    double start = nowMs();
    std::string found;
    bool reached = waitFor([&] {
        found = firstValue(kLocalStorageFile, query);
        return found == storedHex(stamp);
    }, 30);
    if (reached)
        logLine("localstoragefile: in the file %.0f ms after the page set it", nowMs() - start);
    if (!reached) {
        // Where the save stopped: no folder, no file, or a file without the row.
        struct stat info;
        std::string folder = kLocalStorageFile;
        folder.resize(folder.rfind('/'));
        logLine("localstoragefile: folder %s, file %s, %s", stat(folder.c_str(), &info) ? "missing" : "there",
            stat(kLocalStorageFile, &info) ? "missing" : "there", found.empty() ? "no row" : "another value");
    }
    expect(reached, "the value reaches file__0.localstorage", found.empty() ? "no file, no table or no row" : "another value, " + found);
    if (!reached)
        return;

    Biscotti::deleteSiteData();
    start = nowMs();
    bool cleared = waitFor([&] {
        found = firstValue(kLocalStorageFile, query);
        return found.empty();
    }, 30);
    if (cleared)
        logLine("localstoragefile: off the card %.0f ms after deleteSiteData", nowMs() - start);
    expect(cleared, "and deleteSiteData takes it off the card", found);
}

void indexedDB()
{
    beginTest("indexeddb");
    TestView test;
    test.driver.load(testURL("indexeddb.html"));
    std::string rest;
    expect(test.driver.logged(0, "record ", rest, 10) && (rest == "(none)" || rest == "kept"), "the page opens its database", rest);
    rest.clear();
    expect(test.driver.run("storeRecord()", "record now ", rest, 10) && rest == "kept", "a record goes in", rest);
    size_t mark = test.driver.mark();
    test.driver.load(testURL("indexeddb.html"));
    rest.clear();
    expect(test.driver.logged(mark, "record ", rest, 10) && rest == "kept", "and it's there on the next load", rest);
}

std::string readStamp(const char* path)
{
    std::string stamp;
    if (FILE* file = fopen(path, "r")) {
        char text[32] = { };
        if (fgets(text, sizeof(text), file))
            stamp = text;
        fclose(file);
    }
    return stamp;
}

void writeStamp(const char* path, const std::string& stamp)
{
    mkdir(kProbeDir, 0777);
    if (FILE* file = fopen(path, "w")) {
        fputs(stamp.c_str(), file);
        fclose(file);
    }
}

// Files and bytes under folder and the folders in it.
void countFiles(const std::string& folder, int& files, long long& bytes)
{
    DIR* listing = opendir(folder.c_str());
    if (!listing)
        return;
    while (dirent* entry = readdir(listing)) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
            continue;
        std::string path = folder + "/" + entry->d_name;
        struct stat info;
        if (stat(path.c_str(), &info))
            continue;
        if (S_ISDIR(info.st_mode))
            countFiles(path, files, bytes);
        else {
            ++files;
            bytes += info.st_size;
        }
    }
    closedir(listing);
}

std::string indexedDBFiles()
{
    int files = 0;
    long long bytes = 0;
    countFiles(dataDirectory() + "/Cache/IndexedDB", files, bytes);
    return std::to_string(files) + " files, " + std::to_string(bytes) + " bytes";
}

// The record the last run stored has to be there for a page at the next start. Runs before anything
// that deletes site data, and takes the stamp away like cookierestart does.
void indexedDBFromLastRun()
{
    beginTest("indexeddbrestart");
    auto stamp = readStamp(kIndexedDBStampFile);
    unlink(kIndexedDBStampFile);
    logLine("indexeddbrestart: %s under data/Cache/IndexedDB at start", indexedDBFiles().c_str());
    if (stamp.empty()) {
        logLine("indexeddbrestart: no record from an earlier run to look for");
        return;
    }
    TestView test;
    test.driver.load(testURL("indexeddb.html"));
    std::string rest;
    test.driver.run("readStamp()", "stamp ", rest, 10);
    expect(rest == stamp, "the last run's IndexedDB record is there at this start", rest.empty() ? "no answer" : rest);
}

// Stores the record the next run looks for, after every check that deletes site data, and looks for
// the database's files on the card.
void indexedDBToFile()
{
    beginTest("indexeddbfile");
    TestView test;
    test.driver.load(testURL("indexeddb.html"));
    auto stamp = std::to_string(static_cast<long long>(time(nullptr)));
    std::string rest;
    test.driver.run("storeStamp('" + stamp + "')", "stamp now ", rest, 10);
    if (!expect(rest == stamp, "a page stores a record to keep", rest.empty() ? "no answer" : rest))
        return;
    std::string files;
    bool there = waitFor([&] {
        files = indexedDBFiles();
        return files.compare(0, 2, "0 ");
    }, 10);
    logLine("indexeddbfile: %s under data/Cache/IndexedDB", files.c_str());
    expect(there, "and its database is on the card", files);
    writeStamp(kIndexedDBStampFile, stamp);
}

// What document.cookie has for browsertest on a page at httpbin.org, which needs no load, after
// script runs there.
std::string pageCookie(TestView& test, const std::string& script = { })
{
    size_t mark = test.driver.mark();
    test.view.loadHTML("<script>" + script + "var match = document.cookie.match(/(?:^|; )browsertest=([^;]*)/);"
        "console.log('cookie ' + (match ? match[1] : '(none)'));</script>", "https://httpbin.org/");
    std::string rest;
    test.driver.logged(mark, "cookie ", rest, 10);
    return rest;
}

std::string storedCookie()
{
    return firstValue(kCookieJarFile, "SELECT value FROM Cookie WHERE name = 'browsertest'");
}

// Starshot's sign-in is cookies it sets from script. The one the last run set has to still be in the
// file and reach a page's document.cookie. This runs before the checks that delete cookies, and
// takes the stamp away, so a run that stops before setting a new one leaves nothing to look for.
void cookiesFromLastRun()
{
    beginTest("cookierestart");
    auto stamp = readStamp(kCookieStampFile);
    unlink(kCookieStampFile);
    if (stamp.empty()) {
        logLine("cookierestart: no cookie from an earlier run to look for");
        return;
    }
    auto stored = storedCookie();
    expect(stored == stamp, "the last run's cookie is still in cookie.jar.db", stored.empty() ? "no file or no row" : stored);
    TestView test;
    auto seen = pageCookie(test);
    expect(seen == stamp, "and a page gets it from document.cookie", seen);
}

// A cookie a page sets from script for a year has to reach the file and go back to the server. This
// runs last, after the checks that delete cookies, so it's still there for the next run.
void cookieToFile()
{
    beginTest("cookiejar");
    TestView test;
    auto stamp = std::to_string(static_cast<long long>(time(nullptr)));
    auto set = pageCookie(test, "document.cookie = 'browsertest=" + stamp + "; max-age=31536000; path=/';");
    expect(set == stamp, "a page sets a cookie that lasts a year", set);
    // The jar saves 3 s after a change, and the SD card writer's pass can take a few more. The file
    // is read once a second after a flush: a read holds it open, and the writer can't replace a file
    // that's open, so a read every few milliseconds made the save fail.
    std::string stored;
    double nextRead = nowMs() + 3000;
    waitFor([&] {
        if (nowMs() < nextRead)
            return false;
        nextRead = nowMs() + 1000;
        wiiu_writer_flush();
        stored = storedCookie();
        return stored == stamp;
    }, 25);
    if (!expect(stored == stamp, "it reaches cookie.jar.db", stored.empty() ? "no file or no row" : stored))
        return;
    std::string echoed;
    if (test.driver.load("https://httpbin.org/cookies", 30))
        test.driver.run("console.log('echo ' + (JSON.parse(document.body.innerText).cookies.browsertest || '(none)'));", "echo ", echoed, 10);
    expect(echoed == stamp, "and goes back to the server", echoed.empty() ? test.driver.failure : echoed);
    writeStamp(kCookieStampFile, stamp);
}

CheckSet restart(50, [] {
    cookiesFromLastRun();
    indexedDBFromLastRun();
});

CheckSet checks(900, [] {
    fileCalls();
    fileGaps();
    sqliteChecks();
    localStorageFile();
    indexedDB();
});

CheckSet network(1600, cookieToFile);

// Needs no network, but goes after the network checks, since some of them delete site data.
CheckSet last(1700, indexedDBToFile);

} // namespace

} // namespace browsertest
