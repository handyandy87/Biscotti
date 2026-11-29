/*
 * Web storage on memory (WebStorageMemoryWiiU.h) on the Mac, with the host's SQLite. Runs
 * StorageAreaSync's own statements a sync at a time on the file, as WebKit does, and on memory with
 * a save after each sync, and counts the file calls SQLite makes in each. Then checks what the saves
 * leave on the disk: the last image wins, an empty table removes the file, a load takes a save the
 * writer still holds, a hot journal rolls back and a junk file starts empty.
 */

#include "../../../port/Source/WebCore/platform/wiiu/WebStorageMemoryWiiU.h"

#include <cstdlib>
#include <fcntl.h>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

using namespace WebCore;
using namespace WebCore::WebStorageMemoryWiiU;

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

// StorageAreaSync's table and statements, as webkitty has them.
static const char* createSQL = "CREATE TABLE IF NOT EXISTS ItemTable (key TEXT UNIQUE ON CONFLICT REPLACE, value BLOB NOT NULL ON CONFLICT FAIL)";
static const char* insertSQL = "INSERT INTO ItemTable VALUES (?, ?)";

// Every file call SQLite's unix VFS makes through its system call table. fsync isn't in the table.
static int fileCalls;
static sqlite3_syscall_ptr realCalls[15];
static const char* const countedCalls[] = { "open", "close", "access", "stat", "fstat", "lstat", "ftruncate", "fcntl", "read", "pread", "write", "pwrite", "unlink", "mkdir", "rmdir" };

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
    };
    int hooked = 0;
    for (int i = 0; i < 15; ++i) {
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

static bool exists(const std::string& path)
{
    struct stat info;
    return !stat(path.c_str(), &info);
}

// One of StorageAreaSync::sync's transactions: items set keys.
static void syncItems(sqlite3* db, int first, int count, const char* value)
{
    sqlite3_exec(db, "BEGIN", nullptr, nullptr, nullptr);
    sqlite3_stmt* insert = nullptr;
    sqlite3_prepare_v2(db, insertSQL, -1, &insert, nullptr);
    for (int i = first; i < first + count; ++i) {
        std::string key = "key" + std::to_string(i);
        sqlite3_bind_text(insert, 1, key.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_blob(insert, 2, value, static_cast<int>(strlen(value)), SQLITE_TRANSIENT);
        sqlite3_step(insert);
        sqlite3_reset(insert);
    }
    sqlite3_finalize(insert);
    sqlite3_exec(db, "COMMIT", nullptr, nullptr, nullptr);
}

static long long itemCount(sqlite3* db)
{
    return CookieJarMemoryWiiU::queryNumber(db, "SELECT count(*) FROM ItemTable", -1);
}

// What a load of path gives: a :memory: connection with the file's table, as openInMemory makes it.
static sqlite3* load(const std::string& path, CookieJarMemoryWiiU::FileState* stateOut = nullptr, bool* wholeOut = nullptr)
{
    sqlite3* db = nullptr;
    sqlite3_open(":memory:", &db);
    unsigned char* data;
    sqlite3_int64 size;
    auto state = readImage(path, &data, &size);
    bool whole = data && loadImage(db, data, size);
    sqlite3_exec(db, createSQL, nullptr, nullptr, nullptr);
    if (stateOut)
        *stateOut = state;
    if (wholeOut)
        *wholeOut = whole;
    return db;
}

static constexpr int syncs = 30;
static constexpr int itemsPerSync = 5;

static void testFileCalls()
{
    // On the file, as WebKit runs it on the console: journal_mode=TRUNCATE and SQLite's default
    // synchronous=FULL.
    std::string filePath = pathFor("file.localstorage");
    sqlite3* file = nullptr;
    fileCalls = 0;
    sqlite3_open(filePath.c_str(), &file);
    sqlite3_exec(file, "PRAGMA temp_store=MEMORY; PRAGMA journal_mode=TRUNCATE", nullptr, nullptr, nullptr);
    sqlite3_exec(file, createSQL, nullptr, nullptr, nullptr);
    int openCalls = fileCalls;
    fileCalls = 0;
    for (int i = 0; i < syncs; ++i)
        syncItems(file, i * 2, itemsPerSync, "a value of some length that a page keeps");
    int fileSyncCalls = fileCalls;
    CHECK(itemCount(file) == syncs * 2 + itemsPerSync - 2, "file has %lld items", itemCount(file));
    sqlite3_close(file);

    // On memory, with a save after each sync. Nothing SQLite does touches the disk.
    std::string memoryPath = pathFor("memory.localstorage");
    auto& counts = saves();
    unsigned queuedBefore = counts.queued, writtenBefore = counts.written, supersededBefore = counts.superseded;
    fileCalls = 0;
    sqlite3* memory = load(memoryPath);
    uint64_t lastHash = 0;
    for (int i = 0; i < syncs; ++i) {
        syncItems(memory, i * 2, itemsPerSync, "a value of some length that a page keeps");
        save(memory, memoryPath, lastHash);
    }
    int memoryCalls = fileCalls;
    CHECK(!memoryCalls, "memory made %d file calls", memoryCalls);
    CHECK(save(memory, memoryPath, lastHash) == -1, "an unchanged table queued a save");
    wiiu_writer_flush();
    unsigned queued = counts.queued - queuedBefore, written = counts.written - writtenBefore, superseded = counts.superseded - supersededBefore;
    CHECK(queued == syncs, "%u saves queued", queued);
    CHECK(written + superseded == queued && written >= 1, "%u written, %u superseded of %u", written, superseded, queued);
    sqlite3_close(memory);

    sqlite3* again = load(memoryPath);
    CHECK(itemCount(again) == syncs * 2 + itemsPerSync - 2, "the saved file has %lld items", itemCount(again));
    sqlite3_close(again);

    printf("%d syncs of %d items: file %d SQLite file calls plus %d to open; memory 0, then %u saves queued, %u written, %u superseded\n",
        syncs, itemsPerSync, fileSyncCalls, openCalls, queued, written, superseded);
}

static void testRemoveAndPending()
{
    std::string path = pathFor("clear.localstorage");
    sqlite3* db = load(path);
    uint64_t lastHash = 0;
    CHECK(save(db, path, lastHash) == -1, "an empty table with no file queued something");
    syncItems(db, 0, 3, "x");
    CHECK(save(db, path, lastHash) > 0, "no save");
    wiiu_writer_flush();
    CHECK(exists(path), "the file wasn't written");

    // A clear: the table empties, and the file goes rather than holding an empty table.
    sqlite3_exec(db, "DELETE FROM ItemTable", nullptr, nullptr, nullptr);
    CHECK(save(db, path, lastHash) == 0, "the clear didn't queue a removal");
    wiiu_writer_flush();
    CHECK(!exists(path), "the cleared file is still there");
    // A count that fails queues nothing, rather than the removal of a file with items in it.
    syncItems(db, 0, 3, "x");
    CHECK(save(db, path, lastHash) > 0, "no save before the failed count");
    wiiu_writer_flush();
    sqlite3_exec(db, "ALTER TABLE ItemTable RENAME TO Away", nullptr, nullptr, nullptr);
    CHECK(save(db, path, lastHash) == -1, "a failed count queued something");
    wiiu_writer_flush();
    CHECK(exists(path), "a failed count removed the file");
    sqlite3_exec(db, "ALTER TABLE Away RENAME TO ItemTable; DELETE FROM ItemTable", nullptr, nullptr, nullptr);
    CHECK(save(db, path, lastHash) == 0, "the clear after a failed count didn't queue a removal");
    wiiu_writer_flush();
    sqlite3_close(db);

    // A load while the writer holds a newer image takes that image, and a pending removal reads as
    // no file, whatever the disk has.
    sqlite3* source = load(pathFor("none.localstorage"));
    syncItems(source, 0, 7, "y");
    sqlite3_int64 size = 0;
    unsigned char* data = sqlite3_serialize(source, "main", &size, 0);
    sqlite3_close(source);
    auto pending = std::make_shared<Image>();
    pending->path = path;
    pending->data = data;
    pending->size = size;
    {
        std::lock_guard<std::mutex> locker(saves().lock);
        saves().newest[path] = pending;
    }
    sqlite3* fromPending = load(path);
    CHECK(itemCount(fromPending) == 7, "the load didn't take the pending image: %lld items", itemCount(fromPending));
    sqlite3_close(fromPending);
    FILE* junk = fopen(path.c_str(), "wb");
    fputs("old file", junk);
    fclose(junk);
    auto removal = std::make_shared<Image>();
    removal->path = path;
    {
        std::lock_guard<std::mutex> locker(saves().lock);
        saves().newest[path] = removal;
    }
    CookieJarMemoryWiiU::FileState state;
    sqlite3* fromRemoval = load(path, &state);
    CHECK(state == CookieJarMemoryWiiU::FileState::Missing && !itemCount(fromRemoval), "a pending removal still loaded the file");
    sqlite3_close(fromRemoval);
    {
        std::lock_guard<std::mutex> locker(saves().lock);
        saves().newest.erase(path);
    }
    unlink(path.c_str());
}

// The StorageTracker takes WebStorage with the last origin, so a save can land with no folder. It
// makes the folder again, and a save that still fails stays the newest image and is tried again.
static void testFolderGoneAndRetry()
{
    auto& counts = saves();
    std::string path = pathFor("gone/WebStorage/file__0.localstorage");
    sqlite3* db = load(path);
    uint64_t lastHash = 0;
    syncItems(db, 0, 3, "x");
    unsigned failedBefore = counts.failed;
    CHECK(save(db, path, lastHash) > 0, "no save into a missing folder");
    wiiu_writer_flush();
    CHECK(exists(path), "a save into a missing folder wrote no file");
    CHECK(counts.failed == failedBefore, "a missing folder counted as a failed save");
    sqlite3* again = load(path);
    CHECK(itemCount(again) == 3, "the file made in the new folder has %lld items", itemCount(again));
    sqlite3_close(again);
    sqlite3_close(db);

    // A file where the folder should be can't be made over, so the write fails until it's gone.
    retryDelayMs = 50;
    std::string blocker = pathFor("blocked");
    FILE* file = fopen(blocker.c_str(), "wb");
    fputs("not a folder", file);
    fclose(file);
    std::string blockedPath = blocker + "/file__0.localstorage";
    sqlite3* blocked = load(blockedPath);
    lastHash = 0;
    syncItems(blocked, 0, 2, "y");
    failedBefore = counts.failed;
    CHECK(save(blocked, blockedPath, lastHash) > 0, "no save under a file");
    wiiu_writer_flush();
    CHECK(counts.failed > failedBefore, "a save under a file didn't fail");
    CHECK(counts.lastErrno != 0, "no errno kept for the failed save");
    unsigned char* data;
    sqlite3_int64 size;
    CHECK(readImage(blockedPath, &data, &size) == CookieJarMemoryWiiU::FileState::Read && data, "a load didn't take the image that failed to write");
    sqlite3_free(data);
    unlink(blocker.c_str());
    for (int i = 0; i < 100 && !exists(blockedPath); ++i)
        usleep(50000);
    CHECK(exists(blockedPath), "the failed save wasn't written once the folder could be made");
    // The file lands before the writer lets go of the image.
    wiiu_writer_flush();
    {
        std::lock_guard<std::mutex> locker(counts.lock);
        CHECK(!counts.newest.count(blockedPath), "the written image is still the newest");
    }
    sqlite3_close(blocked);
    retryDelayMs = 3000;
}

// Runs the retries here until path's newest image has used up its tries. False when it doesn't.
static bool useUpTries(const std::string& path)
{
    wiiu_writer_flush();
    for (unsigned i = 0; i < maxTries; ++i) {
        {
            std::lock_guard<std::mutex> locker(saves().lock);
            auto it = saves().newest.find(path);
            if (it != saves().newest.end() && it->second->failures >= maxTries)
                return true;
        }
        retryFailed(nullptr);
    }
    std::lock_guard<std::mutex> locker(saves().lock);
    auto it = saves().newest.find(path);
    return it != saves().newest.end() && it->second->failures >= maxTries;
}

// A save or removal that failed every try is queued again by the next save of the same table, rather
// than skipped as unchanged.
static void testFailedSaveSavedAgain()
{
    std::string blocker = pathFor("stuck");
    FILE* file = fopen(blocker.c_str(), "wb");
    fputs("not a folder", file);
    fclose(file);
    std::string path = blocker + "/file__0.localstorage";
    sqlite3* db = load(path);
    uint64_t lastHash = 0;
    syncItems(db, 0, 2, "z");
    CHECK(save(db, path, lastHash) > 0, "no save under a file");
    CHECK(useUpTries(path), "the save under a file didn't use up its tries");
    unlink(blocker.c_str());
    CHECK(save(db, path, lastHash) > 0, "the same table after a failed save queued nothing");
    wiiu_writer_flush();
    CHECK(exists(path), "the failed save wasn't written by the next save");

    // A removal that fails: a folder with a file in it where the file was.
    std::string inside = path + "/x";
    unlink(path.c_str());
    mkdir(path.c_str(), 0777);
    file = fopen(inside.c_str(), "wb");
    fclose(file);
    sqlite3_exec(db, "DELETE FROM ItemTable", nullptr, nullptr, nullptr);
    CHECK(!save(db, path, lastHash), "the clear didn't queue a removal");
    CHECK(useUpTries(path), "the removal of a folder didn't use up its tries");
    unlink(inside.c_str());
    CHECK(!save(db, path, lastHash), "the empty table after a failed removal queued nothing");
    wiiu_writer_flush();
    CHECK(!exists(path), "the failed removal wasn't done by the next save");
    sqlite3_close(db);
}

static std::atomic<bool> writerHeld;

static void holdWriter(void*)
{
    while (writerHeld)
        usleep(1000);
}

// Saves queued while the writer is busy keep one image in memory, not one per save.
static void testSupersededFreed()
{
    std::string path = pathFor("superseded.localstorage");
    sqlite3* db = load(path);
    uint64_t lastHash = 0;
    std::string big(20000, 'b');
    syncItems(db, 0, 5, big.c_str());
    writerHeld = true;
    wiiu_writer_call_as("hold", holdWriter, nullptr);
    sqlite3_int64 imageSize = save(db, path, lastHash);
    sqlite3_int64 before = sqlite3_memory_used();
    for (int i = 0; i < 10; ++i) {
        big[0] = static_cast<char>('c' + i);
        syncItems(db, 0, 1, big.c_str());
        save(db, path, lastHash);
    }
    sqlite3_int64 held = sqlite3_memory_used() - before;
    CHECK(held < 2 * imageSize, "10 superseded saves hold %lld bytes, an image is %lld", static_cast<long long>(held), static_cast<long long>(imageSize));
    writerHeld = false;
    wiiu_writer_flush();
    sqlite3_close(db);
    sqlite3* again = load(path);
    CHECK(itemCount(again) == 5, "the last save has %lld items", itemCount(again));
    sqlite3_close(again);
}

static void testJournalAndJunk()
{
    // A file-mode run stopped mid-commit: the child spills its changes to the file and exits with the
    // journal still there.
    std::string path = pathFor("journal.localstorage");
    sqlite3* before = nullptr;
    sqlite3_open(path.c_str(), &before);
    sqlite3_exec(before, "PRAGMA journal_mode=TRUNCATE", nullptr, nullptr, nullptr);
    sqlite3_exec(before, createSQL, nullptr, nullptr, nullptr);
    syncItems(before, 0, 4, "kept");
    sqlite3_close(before);
    pid_t child = fork();
    if (!child) {
        sqlite3* db = nullptr;
        sqlite3_open(path.c_str(), &db);
        sqlite3_exec(db, "PRAGMA journal_mode=TRUNCATE; PRAGMA cache_size=1; BEGIN", nullptr, nullptr, nullptr);
        std::string big(4000, 'z');
        for (int i = 0; i < 200; ++i) {
            std::string sql = "INSERT INTO ItemTable VALUES ('spill" + std::to_string(i) + "', '" + big + "')";
            sqlite3_exec(db, sql.c_str(), nullptr, nullptr, nullptr);
        }
        _exit(0);
    }
    int status = 0;
    waitpid(child, &status, 0);
    struct stat info;
    bool hot = !stat((path + "-journal").c_str(), &info) && info.st_size > 0;
    CHECK(hot, "the child left no journal");
    bool whole = false;
    sqlite3* rolled = load(path, nullptr, &whole);
    CHECK(whole && itemCount(rolled) == 4, "after the rollback %lld items", itemCount(rolled));
    sqlite3_close(rolled);
    wiiu_writer_flush();
    CHECK(!exists(path + "-journal"), "the journal is still there");

    // A file that isn't a database starts empty, and the first save writes over it.
    std::string junkPath = pathFor("junk.localstorage");
    FILE* junk = fopen(junkPath.c_str(), "wb");
    fputs("this is not a database, just some bytes that happen to be here", junk);
    fclose(junk);
    sqlite3* fresh = load(junkPath, nullptr, &whole);
    CHECK(!whole && !itemCount(fresh), "the junk file loaded");
    uint64_t lastHash = 1;
    syncItems(fresh, 0, 2, "new");
    CHECK(save(fresh, junkPath, lastHash) > 0, "no save over the junk");
    wiiu_writer_flush();
    sqlite3_close(fresh);
    sqlite3* reread = load(junkPath, nullptr, &whole);
    CHECK(whole && itemCount(reread) == 2, "the save over the junk has %lld items", itemCount(reread));
    sqlite3_close(reread);
}

static std::string readText(const char* path)
{
    std::string text;
    if (FILE* file = path ? fopen(path, "rb") : nullptr) {
        char buffer[65536];
        size_t got;
        while ((got = fread(buffer, 1, sizeof(buffer), file)) > 0)
            text.append(buffer, got);
        fclose(file);
    }
    return text;
}

// The final sync count, and that the exit waits on it: StorageAreaSync::scheduleFinalSync in patch
// counts each final sync up and its storage thread job down, and WebProcess.cpp's waitForThreads
// keeps waiting while any run.
static void testFinalSyncs(const char* patch, const char* webProcess)
{
    CHECK(finalSyncsRunning() == 0, "none at the start");
    finalSyncStarted();
    finalSyncStarted();
    finalSyncDone();
    CHECK(finalSyncsRunning() == 1, "two started, one done: %d", finalSyncsRunning());
    finalSyncDone();
    CHECK(finalSyncsRunning() == 0, "all done");

    std::string source = readText(patch);
    size_t start = source.find("void StorageAreaSync::scheduleFinalSync()");
    size_t started = source.find("WebStorageMemoryWiiU::finalSyncStarted();", start);
    size_t dispatch = source.find("m_syncManager->dispatch([protector] {", started);
    size_t done = source.find("WebStorageMemoryWiiU::finalSyncDone();", dispatch);
    CHECK(start != std::string::npos && started != std::string::npos && dispatch != std::string::npos && done != std::string::npos
            && done - start < 1000,
        "scheduleFinalSync counts its sync up before the dispatch and down in it");

    std::string process = readText(webProcess);
    size_t wait = process.find("void WebProcess::waitForThreads()");
    CHECK(wait != std::string::npos && process.find("syncs = WebStorageMemoryWiiU::finalSyncsRunning();", wait) != std::string::npos
            && process.find("while (last || syncs > 0)", wait) != std::string::npos,
        "waitForThreads waits for the final syncs");
}

int main(int argc, char** argv)
{
    snprintf(directory, sizeof(directory), "/tmp/webstorage-test.XXXXXX");
    if (!mkdtemp(directory)) {
        perror("mkdtemp");
        return 1;
    }
    sqlite3_config(SQLITE_CONFIG_MEMSTATUS, 1);
    countFileCalls();
    wiiu_writer_start();

    testFileCalls();
    testRemoveAndPending();
    testFolderGoneAndRetry();
    testFailedSaveSavedAgain();
    testSupersededFreed();
    testJournalAndJunk();
    testFinalSyncs(argc > 2 ? argv[1] : nullptr, argc > 2 ? argv[2] : nullptr);

    wiiu_writer_stop();
    std::string remove = std::string("rm -rf '") + directory + "'";
    if (system(remove.c_str()))
        fprintf(stderr, "couldn't remove %s\n", directory);
    if (failures) {
        fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    printf("webstorage-test: all passed\n");
    return 0;
}
