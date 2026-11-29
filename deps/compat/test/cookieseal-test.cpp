/*
 * The sealed cookie jar (CookieJarSealWiiU.h) on the Mac, with the host's SQLite and OpenSSL. Saves a
 * jar through the SD card writer sealed and reads it back the way CookieJarDB does: a round trip, a
 * plain file opened and sealed by the next save, every changed byte, a cut file, another key, no
 * key, the unused timeout, and no cookie value anywhere in a sealed file.
 */

#include "../../../port/Source/WebCore/platform/wiiu/CookieJarMemoryWiiU.h"
#include "../../../port/Source/WebCore/platform/wiiu/CookieJarSealWiiU.h"

#include <ctime>
#include <string>
#include <unistd.h>
#include <vector>

using namespace WebCore;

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

static const char* const schema[] = {
    "CREATE TABLE IF NOT EXISTS Cookie ("
    "  name TEXT NOT NULL, value TEXT, domain TEXT NOT NULL, path TEXT NOT NULL, expires INTEGER NOT NULL,"
    "  size INTEGER NOT NULL, session INTEGER NOT NULL, httponly INTEGER NOT NULL DEFAULT 0,"
    "  secure INTEGER NOT NULL DEFAULT 0, lastupdated INTEGER NOT NULL DEFAULT CURRENT_TIMESTAMP,"
    "  UNIQUE(name, domain, path));",
    "PRAGMA user_version=1",
};

static const std::string key = "Biscotti cookie jar\nFGW\nFW000000000";
static const std::string otherKey = "Biscotti cookie jar\nFGW\nFW999999999";
static const char* const secret = "s3ss10n-v4lu3-that-must-not-show";

// OpenSSL's allocator, with a countdown: once it reaches 0, that allocation fails. Negative never fails.
static int allocationsLeft = -1;
static bool allocationFailed;

static void* countedMalloc(size_t size, const char*, int)
{
    if (allocationsLeft >= 0 && !allocationsLeft--) {
        allocationFailed = true;
        return nullptr;
    }
    return malloc(size);
}

static void* countedRealloc(void* pointer, size_t size, const char*, int)
{
    if (allocationsLeft >= 0 && !allocationsLeft--) {
        allocationFailed = true;
        return nullptr;
    }
    return realloc(pointer, size);
}

static void countedFree(void* pointer, const char*, int)
{
    free(pointer);
}

static int64_t nowSeconds()
{
    return static_cast<int64_t>(time(nullptr));
}

static sqlite3* jarWithCookies()
{
    sqlite3* jar = CookieJarMemoryWiiU::openScratch();
    for (const char* sql : schema)
        sqlite3_exec(jar, sql, nullptr, nullptr, nullptr);
    std::string insert = std::string("INSERT INTO Cookie (name, value, domain, path, expires, size, session, httponly, secure) VALUES "
        "('reddit_session', '") + secret + "', '.reddit.com', '/', " + std::to_string((nowSeconds() + 86400) * 1000) + ", 30, 0, 1, 1),"
        "('loid', 'x', '.reddit.com', '/', " + std::to_string((nowSeconds() + 86400) * 1000) + ", 1, 0, 0, 1)";
    CHECK(sqlite3_exec(jar, insert.c_str(), nullptr, nullptr, nullptr) == SQLITE_OK, "%s", sqlite3_errmsg(jar));
    return jar;
}

static std::string path;

static std::string readAll()
{
    std::string out;
    if (FILE* file = fopen(path.c_str(), "rb")) {
        char buffer[4096];
        size_t count;
        while ((count = fread(buffer, 1, sizeof(buffer), file)) > 0)
            out.append(buffer, count);
        fclose(file);
    }
    return out;
}

static void writeAll(const std::string& bytes)
{
    CHECK(!wiiu_save_file(path.c_str(), bytes.data(), bytes.size()), "write %s", path.c_str());
}

// A save the way CookieJarDB::save makes one, waited for.
static void save(sqlite3* jar, const CookieJarSealWiiU::Settings& settings, const std::string& material, int64_t now)
{
    sqlite3_int64 size = 0;
    int count = 0;
    unsigned char* image = CookieJarMemoryWiiU::buildImage(jar, now * 1000, &size, &count);
    CHECK(image && count == 2, "built %d cookies", count);
    image = CookieJarSealWiiU::forSave(image, &size, now, settings, material);
    CHECK(image, "forSave gave an image");
    if (!image)
        return;
    CHECK(!wiiu_save_file(path.c_str(), image, static_cast<size_t>(size)), "save");
    sqlite3_free(image);
}

// The read the way CookieJarDB::openInMemory makes one. Returns the cookies loaded, or -1.
static int load(const std::string& material, unsigned unusedDays, int64_t now, CookieJarSealWiiU::Open* result)
{
    unsigned char* image = nullptr;
    sqlite3_int64 size = 0;
    auto state = CookieJarMemoryWiiU::readFile(path.c_str(), &image, &size);
    CHECK(state == CookieJarMemoryWiiU::FileState::Read, "read");
    int64_t savedAt = 0;
    *result = CookieJarSealWiiU::open(&image, &size, now, material, unusedDays, &savedAt);
    if (!image)
        return -1;
    if (*result == CookieJarSealWiiU::Open::NoKey) {
        sqlite3_free(image);
        return -1;
    }
    sqlite3* jar = CookieJarMemoryWiiU::openScratch();
    for (const char* sql : schema)
        sqlite3_exec(jar, sql, nullptr, nullptr, nullptr);
    int found = 0;
    int kept = CookieJarMemoryWiiU::loadImage(jar, image, size, now * 1000, &found);
    sqlite3_close(jar);
    return kept;
}

int main()
{
    CHECK(CRYPTO_set_mem_functions(countedMalloc, countedRealloc, countedFree), "OpenSSL's allocator can't be set");
    char folder[] = "/tmp/cookieseal-test-XXXXXX";
    CHECK(mkdtemp(folder), "mkdtemp");
    path = std::string(folder) + "/cookie.jar.db";
    wiiu_writer_start();

    using CookieJarSealWiiU::Open;
    CookieJarSealWiiU::Settings on = CookieJarSealWiiU::readSettings("1", nullptr);
    CookieJarSealWiiU::Settings off = CookieJarSealWiiU::readSettings(nullptr, nullptr);
    CHECK(on.seal && on.unusedDays == 30, "WEBKIT_COOKIE_JAR_SEAL=1 seals, 30 days");
    CHECK(!off.seal, "unset leaves the jar plain");
    CHECK(!CookieJarSealWiiU::readSettings("0", "7").seal && CookieJarSealWiiU::readSettings("0", "7").unusedDays == 7, "0 and 7 days");
    CHECK(CookieJarSealWiiU::readSettings("1", "x").unusedDays == 30 && CookieJarSealWiiU::readSettings("1", "0").unusedDays == 0,
        "a bad day count keeps 30, 0 is never");
    int64_t now = nowSeconds();

    // A plain jar from before: opens plain, and the plan seals it at the next save.
    sqlite3* jar = jarWithCookies();
    save(jar, off, key, now);
    CHECK(readAll().find(secret) != std::string::npos, "a plain jar holds its values as they are");
    Open result;
    CHECK(load(key, 30, now, &result) == 2 && result == Open::Plain, "a plain jar loads, result %d", static_cast<int>(result));
    CHECK(CookieJarSealWiiU::planFor(Open::Plain, on).saveSoon && !CookieJarSealWiiU::planFor(Open::Plain, off).saveSoon,
        "a plain jar is sealed soon with the switch on, left alone with it off");

    // Sealed: nothing readable, round trip, restamped soon.
    save(jar, on, key, now);
    std::string sealed = readAll();
    CHECK(sealed.compare(0, 4, "CRJS") == 0, "the file starts CRJS");
    CHECK(sealed.find(secret) == std::string::npos && sealed.find("reddit") == std::string::npos && sealed.find("SQLite") == std::string::npos,
        "no value, domain or SQLite header shows in a sealed file");
    CHECK(load(key, 30, now, &result) == 2 && result == Open::Opened, "a sealed jar loads both cookies, result %d", static_cast<int>(result));
    CHECK(CookieJarSealWiiU::planFor(Open::Opened, on).saveSoon, "an opened jar is saved again soon, which restamps it");
    save(jar, on, key, now);
    CHECK(readAll() != sealed, "each save has its own salt and nonce");

    // With the switch off a sealed file still opens, and the next save is plain.
    CHECK(load(key, 30, now, &result) == 2 && result == Open::Opened, "the switch off still opens a sealed jar");
    CHECK(CookieJarSealWiiU::planFor(Open::Opened, off).saveSoon, "and saves it plain soon");

    // Unused: older than the limit opens empty, 0 days never times out, a clock that went back is fine.
    save(jar, on, key, now - 31 * 86400);
    CHECK(load(key, 30, now, &result) == -1 && result == Open::Unused, "31 days unused opens empty, result %d", static_cast<int>(result));
    CHECK(CookieJarSealWiiU::planFor(Open::Unused, on).saveSoon, "and the file is written over soon");
    save(jar, on, key, now - 29 * 86400);
    CHECK(load(key, 30, now, &result) == 2 && result == Open::Opened, "29 days opens");
    save(jar, on, key, now - 400 * 86400);
    CHECK(load(key, 0, now, &result) == 2 && result == Open::Opened, "0 days never times out");
    save(jar, on, key, now + 86400);
    CHECK(load(key, 30, now, &result) == 2 && result == Open::Opened, "saved in the future opens");

    // Another console's key, and no key.
    save(jar, on, key, now);
    CHECK(load(otherKey, 30, now, &result) == -1 && result == Open::Broken, "another key doesn't open it");
    CHECK(load("", 30, now, &result) == -1 && result == Open::NoKey, "no key leaves it alone");
    CHECK(CookieJarSealWiiU::planFor(Open::NoKey, on).keepOff, "no key keeps the jar off the file");
    {
        sqlite3_int64 size = 0;
        int count = 0;
        unsigned char* image = CookieJarMemoryWiiU::buildImage(jar, now * 1000, &size, &count);
        CHECK(!CookieJarSealWiiU::forSave(image, &size, now, on, "") && !size, "no key, no save, never a plain one");
    }

    // A heap with no room for the plain image leaves the file and the image alone, rather than
    // calling it broken and letting the next save write an empty jar over it.
    save(jar, on, key, now);
    {
        unsigned char* image = nullptr;
        sqlite3_int64 size = 0;
        CHECK(CookieJarMemoryWiiU::readFile(path.c_str(), &image, &size) == CookieJarMemoryWiiU::FileState::Read, "read for no memory");
        std::string before = readAll();
        sqlite3_hard_heap_limit64(sqlite3_memory_used() + 64);
        int64_t savedAt = 0;
        Open result = CookieJarSealWiiU::open(&image, &size, now, key, 30, &savedAt);
        sqlite3_hard_heap_limit64(0);
        CHECK(result == Open::NoKey && image && size == static_cast<sqlite3_int64>(before.size()), "no memory keeps the sealed image, result %d", static_cast<int>(result));
        CHECK(CookieJarSealWiiU::planFor(result, on).keepOff && !CookieJarSealWiiU::planFor(result, on).saveSoon, "and the jar stays off the file");
        CHECK(readAll() == before, "the file is as it was");
        sqlite3_free(image);
    }

    // An OpenSSL allocation that fails anywhere in an open, the key's or the cipher's, leaves the
    // sealed image alone too. Each pass fails the next allocation along.
    {
        std::string before = readAll();
        int failedPasses = 0;
        int passes = 0;
        for (int n = 0; n < 200; ++n) {
            unsigned char* image = nullptr;
            sqlite3_int64 size = 0;
            CookieJarMemoryWiiU::readFile(path.c_str(), &image, &size);
            int64_t savedAt = 0;
            allocationFailed = false;
            allocationsLeft = n;
            Open result = CookieJarSealWiiU::open(&image, &size, now, key, 30, &savedAt);
            allocationsLeft = -1;
            ++passes;
            if (!allocationFailed) {
                CHECK(result == Open::Opened, "with every allocation there, result %d", static_cast<int>(result));
                sqlite3_free(image);
                break;
            }
            bool kept = result == Open::NoKey && image && size == static_cast<sqlite3_int64>(before.size())
                && !memcmp(image, before.data(), before.size());
            if (result != Open::Opened && !kept) {
                ++failedPasses;
                CHECK(false, "allocation %d failing gave result %d, image %s", n, static_cast<int>(result), image ? "changed" : "dropped");
            }
            sqlite3_free(image);
        }
        CHECK(!failedPasses, "%d of %d failed allocations lost the sealed image", failedPasses, passes);
        printf("a failed OpenSSL allocation in an open: %d points, the sealed image kept at each\n", passes - 1);
    }

    // Every changed byte and every cut fails.
    sealed = readAll();
    int opened = 0;
    for (size_t i = 0; i < sealed.size(); ++i) {
        std::string changed = sealed;
        changed[i] = static_cast<char>(changed[i] ^ 0x01);
        writeAll(changed);
        if (load(key, 0, now, &result) >= 0 || (result != Open::Broken && result != Open::Plain))
            ++opened;
    }
    CHECK(!opened, "%d of %zu changed bytes still opened", opened, sealed.size());
    for (size_t cut : { size_t(5), CookieJarSealWiiU::headerSize, sealed.size() - 1 }) {
        writeAll(sealed.substr(0, cut));
        CHECK(load(key, 30, now, &result) == -1 && result == Open::Broken, "cut at %zu doesn't open", cut);
    }

    sqlite3_close(jar);
    wiiu_writer_stop();
    unlink(path.c_str());
    rmdir(folder);
    if (failures) {
        fprintf(stderr, "%d failed\n", failures);
        return 1;
    }
    printf("cookieseal-test: all passed\n");
    return 0;
}
