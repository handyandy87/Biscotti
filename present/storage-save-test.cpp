// The HOME release's storage save: Biscotti::App's release against a stand-in ProcUI, a stand-in
// engine thread serving StorageSave.h the way Biscotti::iterate() does, and a cookie jar on the
// host's SQLite saved the way CookieJarDB saves it, through libwiiucompat's real SD card writer.

#include "CookieJarMemoryWiiU.h"
#include "BiscottiApp.h"
#include "StorageSave.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <thread>
#include <unistd.h>
#include <vector>

using namespace WebCore::CookieJarMemoryWiiU;

static int failures;

// What BiscottiLog.h calls. The test has no log.txt.
extern "C" {
void wiiu_diag_start(const char*, const char*) { }
void wiiu_diag_stop(void) { }
}

#define CHECK(condition, ...)                                    \
    do {                                                         \
        if (!(condition)) {                                      \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
            fprintf(stderr, __VA_ARGS__);                        \
            fputc('\n', stderr);                                 \
            ++failures;                                          \
        }                                                        \
    } while (0)

static uint64_t nowMs()
{
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

static void sleepMs(unsigned ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

static sqlite3_int64 wallMs() { return static_cast<sqlite3_int64>(time(nullptr)) * 1000; }

// CookieJarDB's schema, as webkitty has it.
static const char* const schema[] = {
    "CREATE TABLE IF NOT EXISTS Cookie ("
    "  name TEXT NOT NULL, value TEXT, domain TEXT NOT NULL, path TEXT NOT NULL, expires INTEGER NOT NULL,"
    "  size INTEGER NOT NULL, session INTEGER NOT NULL, httponly INTEGER NOT NULL DEFAULT 0,"
    "  secure INTEGER NOT NULL DEFAULT 0, lastupdated INTEGER NOT NULL DEFAULT CURRENT_TIMESTAMP,"
    "  UNIQUE(name, domain, path));",
    "PRAGMA user_version=1",
};

static sqlite3* openJar()
{
    sqlite3* jar = openScratch();
    for (const char* sql : schema)
        CHECK(sqlite3_exec(jar, sql, nullptr, nullptr, nullptr) == SQLITE_OK, "%s", sqlite3_errmsg(jar));
    return jar;
}

// The jar as CookieJarDB keeps it on the console: in memory, a change starts the 3 s save timer,
// and saveNow() queues the save at once. Only its engine thread touches it.
struct Jar {
    sqlite3* db { openJar() };
    std::string path;
    bool changed { false };
    uint64_t saveAt { 0 };

    void set(const char* name, const char* value)
    {
        std::string sql = std::string("INSERT OR REPLACE INTO Cookie (name, value, domain, path, expires, size, session) VALUES ('")
            + name + "', '" + value + "', '.example.com', '/', " + std::to_string(wallMs() + 86400000) + ", 1, 0)";
        CHECK(sqlite3_exec(db, sql.c_str(), nullptr, nullptr, nullptr) == SQLITE_OK, "%s", sqlite3_errmsg(db));
        if (!changed)
            saveAt = nowMs() + 3000;
        changed = true;
    }

    int saveNow()
    {
        if (!changed)
            return -1;
        sqlite3_int64 size;
        int count;
        unsigned char* image = buildImage(db, wallMs(), &size, &count);
        CHECK(image, "no image");
        changed = false;
        queueSave(path.c_str(), image, size);
        return count;
    }

    void timer()
    {
        if (changed && nowMs() >= saveAt)
            saveNow();
    }
};

// The engine thread: each pass serves the release's ask first, as Biscotti::iterate() does, then
// the jar's own timer. stuck holds it inside a pass, as a long script would.
struct Engine {
    Jar jar;
    std::atomic<bool> stop { false };
    std::atomic<bool> stuck { false };
    std::mutex lock;
    std::vector<std::function<void(Jar&)>> work;
    std::thread thread;

    void start()
    {
        Biscotti::storageSaveRequests().attach();
        thread = std::thread([this] {
            while (!stop) {
                while (stuck && !stop)
                    sleepMs(1);
                Biscotti::storageSaveRequests().serve([this] {
                    int count = jar.saveNow();
                    return count < 0 ? std::string("no cookie changes to save") : "cookie jar save of " + std::to_string(count) + " cookies queued";
                });
                {
                    std::lock_guard<std::mutex> locker(lock);
                    for (auto& job : work)
                        job(jar);
                    work.clear();
                }
                jar.timer();
                sleepMs(16);
            }
        });
    }

    void run(std::function<void(Jar&)> job)
    {
        std::lock_guard<std::mutex> locker(lock);
        work.push_back(std::move(job));
    }

    void finish()
    {
        stop = true;
        thread.join();
        Biscotti::storageSaveRequests().detach();
        sqlite3_close(jar.db);
    }
};

// One HOME release through Biscotti::App, with ProcUI's release callbacks run highest priority
// first.
struct Release {
    std::vector<std::string> lines;
    std::map<std::string, std::string> env;
    uint64_t storageMs { 0 };

    bool has(const std::string& text) const
    {
        for (auto& line : lines)
            if (line.find(text) != std::string::npos)
                return true;
        return false;
    }

    size_t indexOf(const std::string& text) const
    {
        for (size_t i = 0; i < lines.size(); ++i)
            if (lines[i].find(text) != std::string::npos)
                return i;
        return lines.size();
    }

    void run()
    {
        std::multimap<uint32_t, std::function<void()>, std::greater<uint32_t>> releases;
        int passes = 0;
        Biscotti::AppPlatform platform;
        platform.onForeground = [&](bool acquire, uint32_t priority, std::function<void()> callback) {
            if (!acquire)
                releases.emplace(priority, std::move(callback));
        };
        platform.running = [&] {
            if (passes++ == 1) {
                for (auto& [priority, callback] : releases) {
                    uint64_t start = nowMs();
                    callback();
                    if (priority == Biscotti::kStorageSavePriority)
                        storageMs = nowMs() - start;
                }
            }
            return passes < 3;
        };
        platform.nudgeWriter = [] { wiiu_writer_nudge(); };
        platform.saveStorageFor = [](unsigned ms) {
            return Biscotti::storageSaveRequests().requestWithin(ms, nowMs, [] { sleepMs(1); });
        };
        platform.milliseconds = nowMs;
        platform.sleepMs = sleepMs;
        platform.getenv = [this](const char* name) -> const char* {
            auto it = env.find(name);
            return it == env.end() ? nullptr : it->second.c_str();
        };
        platform.log = [this](const std::string& line) { lines.push_back(line); };
        Biscotti::App app("storage-save-test", { }, { }, platform);
        app.run();
    }
};

static bool waitFor(const std::function<bool()>& done, unsigned ms)
{
    uint64_t start = nowMs();
    while (!done()) {
        if (nowMs() - start >= ms)
            return false;
        sleepMs(1);
    }
    return true;
}

static std::string valueOnDisk(const std::string& path, const char* name)
{
    unsigned char* image;
    sqlite3_int64 size;
    if (readFile(path.c_str(), &image, &size) != FileState::Read)
        return "(no file)";
    sqlite3* jar = openJar();
    int found = 0;
    std::string value = "(not there)";
    if (loadImage(jar, image, size, wallMs(), &found) >= 0) {
        sqlite3_stmt* statement = nullptr;
        sqlite3_prepare_v2(jar, "SELECT value FROM Cookie WHERE name = ?", -1, &statement, nullptr);
        sqlite3_bind_text(statement, 1, name, -1, SQLITE_STATIC);
        if (sqlite3_step(statement) == SQLITE_ROW)
            value = reinterpret_cast<const char*>(sqlite3_column_text(statement, 0));
        sqlite3_finalize(statement);
    }
    sqlite3_close(jar);
    return value;
}

static char directory[256];

// A cookie set 1 s before the release, still inside the jar's 3 s timer, is on disk once the
// release's nudge has run the writer, and before the timer would have saved it.
static void testCookieSetBeforeRelease()
{
    Engine engine;
    engine.jar.path = std::string(directory) + "/cookie.jar.db";
    engine.start();
    engine.run([](Jar& jar) { jar.set("sid", "signed-in"); });
    uint64_t set = nowMs();
    sleepMs(1000);
    CHECK(valueOnDisk(engine.jar.path, "sid") == "(no file)", "saved before the release");

    unsigned writtenBefore = saves().written;
    Release release;
    release.run();
    CHECK(release.has("app: release: storage saved in"), "no storage line");
    CHECK(release.has("cookie jar save of 1 cookies queued"), "the save didn't queue the cookie");
    CHECK(release.indexOf("storage saved") < release.indexOf("suspend starting"), "the save isn't first");
    CHECK(release.indexOf("storage saved") < release.indexOf("SD card writer nudged"), "the save isn't before the nudge");
    CHECK(waitFor([&] { return saves().written > writtenBefore; }, 1000), "the writer didn't save the jar");
    CHECK(nowMs() - set < 3000, "on disk only after %u ms, the timer's time", static_cast<unsigned>(nowMs() - set));
    CHECK(valueOnDisk(engine.jar.path, "sid") == "signed-in", "on disk: %s", valueOnDisk(engine.jar.path, "sid").c_str());
    engine.finish();
}

// An engine thread stuck inside a pass: the release gives up inside BISCOTTI_APP_SAVE_MS and goes on to
// the nudge, and the save still gets queued once the engine thread gets to it.
static void testStuckStoreGivesUp()
{
    Engine engine;
    engine.jar.path = std::string(directory) + "/stuck.jar.db";
    engine.start();
    engine.run([](Jar& jar) { jar.set("late", "kept"); });
    sleepMs(100);
    engine.stuck = true;
    sleepMs(50);

    Release release;
    release.env["BISCOTTI_APP_SAVE_MS"] = "80";
    release.run();
    CHECK(release.has("app: release: storage save gave up after"), "no give-up line");
    CHECK(release.storageMs >= 80 && release.storageMs < 200, "the storage step took %u ms", static_cast<unsigned>(release.storageMs));
    CHECK(release.has("SD card writer nudged"), "the nudge didn't come after the give-up");
    CHECK(release.has("app: release: done in"), "the release didn't finish");

    unsigned writtenBefore = saves().written;
    engine.stuck = false;
    // With no nudge after it, the late save waits for the writer's next regular pass.
    CHECK(waitFor([&] { return saves().queued > 0 || saves().written > writtenBefore; }, 1000), "the late save didn't reach the writer");
    wiiu_writer_flush();
    CHECK(valueOnDisk(engine.jar.path, "late") == "kept", "on disk: %s", valueOnDisk(engine.jar.path, "late").c_str());
    engine.finish();
}

// No engine thread serving saves, and BISCOTTI_APP_SAVE_MS=0: the release doesn't wait at all.
static void testNoWait()
{
    Release none;
    none.run();
    CHECK(none.has("app: release: no storage save, no engine thread serves it"), "no line for a missing engine thread");
    CHECK(none.storageMs < 20, "waited %u ms with no engine thread", static_cast<unsigned>(none.storageMs));

    Engine engine;
    engine.jar.path = std::string(directory) + "/off.jar.db";
    engine.start();
    Release off;
    off.env["BISCOTTI_APP_SAVE_MS"] = "0";
    off.run();
    CHECK(off.has("app: release: no storage save (BISCOTTI_APP_SAVE_MS=0)"), "no line for the switch");
    CHECK(off.storageMs < 20, "waited %u ms with the switch off", static_cast<unsigned>(off.storageMs));

    // Nothing changed since the last save: the engine thread answers without queuing anything.
    Release quiet;
    quiet.run();
    CHECK(quiet.has("no cookie changes to save"), "a save with nothing to save");
    engine.finish();
}

static void testSaveMs()
{
    CHECK(Biscotti::appSaveMs(nullptr) == Biscotti::kSaveDefaultMs, "unset");
    CHECK(Biscotti::appSaveMs("") == Biscotti::kSaveDefaultMs, "empty");
    CHECK(Biscotti::appSaveMs("0") == 0, "0");
    CHECK(Biscotti::appSaveMs("400") == 400, "400");
    CHECK(Biscotti::appSaveMs("5000") == Biscotti::kSaveLimitMs, "past the limit");
    CHECK(Biscotti::appSaveMs("off") == Biscotti::kSaveDefaultMs, "words keep the default");
    CHECK(Biscotti::appSaveMs("-5") == Biscotti::kSaveDefaultMs, "a sign keeps the default");
    CHECK(Biscotti::appSaveMs("250ms") == Biscotti::kSaveDefaultMs, "trailing text keeps the default");
}

int main()
{
    snprintf(directory, sizeof(directory), "%s", "/tmp/storage-save-test-XXXXXX");
    if (const char* tmp = getenv("TMPDIR"))
        snprintf(directory, sizeof(directory), "%s/storage-save-test-XXXXXX", tmp);
    if (!mkdtemp(directory)) {
        perror("mkdtemp");
        return 1;
    }
    wiiu_writer_start();
    testSaveMs();
    testCookieSetBeforeRelease();
    testStuckStoreGivesUp();
    testNoWait();
    wiiu_writer_stop();
    if (failures) {
        fprintf(stderr, "%d failed\n", failures);
        return 1;
    }
    printf("storage-save-test: all passed\n");
    return 0;
}
