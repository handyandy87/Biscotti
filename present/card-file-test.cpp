// CardFile.h on a temp folder: readFile's answers and read calls, through short reads too, writeFile
// in place and through short and failed writes, writeFileAtomic's suffix and sync options, the
// rename fallback with a .new suffix, and no FILE* call from any of them.
// make card-file-test runs it.

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

// Calls this program makes while a check watches. These stand in front of the Mac's own, so
// CardFile.h's calls land here too.
static bool watching = false;
static int stdioCalls = 0;
static std::vector<std::string> events;

// write: 0 passes it on, else each call writes at most writeStep bytes and fails once writeBudget
// bytes are down. read: 0 passes it on, else each call reads at most readStep bytes, and readCalls
// counts the calls on files. fsync: failSync makes it fail.
static size_t writeStep = 0;
static size_t writeBudget = 0;
static size_t readStep = 0;
static int readCalls = 0;
static bool failSync = false;

template<typename Function>
static Function real(const char* name)
{
    return reinterpret_cast<Function>(dlsym(RTLD_NEXT, name));
}

extern "C" FILE* fopen(const char* path, const char* mode)
{
    stdioCalls += watching;
    static auto next = real<FILE* (*)(const char*, const char*)>("fopen");
    return next(path, mode);
}

extern "C" int fclose(FILE* file)
{
    stdioCalls += watching;
    static auto next = real<int (*)(FILE*)>("fclose");
    return next(file);
}

extern "C" size_t fread(void* buffer, size_t size, size_t count, FILE* file)
{
    stdioCalls += watching;
    static auto next = real<size_t (*)(void*, size_t, size_t, FILE*)>("fread");
    return next(buffer, size, count, file);
}

extern "C" size_t fwrite(const void* buffer, size_t size, size_t count, FILE* file)
{
    stdioCalls += watching;
    static auto next = real<size_t (*)(const void*, size_t, size_t, FILE*)>("fwrite");
    return next(buffer, size, count, file);
}

extern "C" ssize_t write(int fd, const void* buffer, size_t size)
{
    static auto next = real<ssize_t (*)(int, const void*, size_t)>("write");
    if (!writeStep || fd <= 2)
        return next(fd, buffer, size);
    if (!writeBudget) {
        errno = ENOSPC;
        return -1;
    }
    size_t step = size < writeStep ? size : writeStep;
    step = step < writeBudget ? step : writeBudget;
    writeBudget -= step;
    return next(fd, buffer, step);
}

extern "C" ssize_t read(int fd, void* buffer, size_t size)
{
    static auto next = real<ssize_t (*)(int, void*, size_t)>("read");
    readCalls += fd > 2;
    if (readStep && fd > 2 && size > readStep)
        size = readStep;
    return next(fd, buffer, size);
}

extern "C" int fsync(int fd)
{
    static auto next = real<int (*)(int)>("fsync");
    events.push_back("fsync");
    if (failSync) {
        errno = EIO;
        return -1;
    }
    return next(fd);
}

// 0: the Mac's own rename. 1: refuse to rename over a file, like the console's card. 2: always fail.
static int renameMode = 0;

static bool exists(const std::string& path)
{
    struct stat info;
    return stat(path.c_str(), &info) == 0;
}

static int testRename(const char* from, const char* to)
{
    events.push_back(std::string("rename ") + from);
    if (renameMode == 2 || (renameMode == 1 && exists(to)))
        return -1;
    return ::rename(from, to);
}

#define PRESENT_CARD_RENAME testRename
#include "CardFile.h"
#include "ReplacementFiles.h"

using namespace Present;

static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); ++failures; } } while (0)

static std::string slurp(const std::string& path)
{
    std::string text;
    char buffer[256];
    ssize_t got = readFileUpTo(path, buffer, sizeof(buffer));
    if (got > 0)
        text.assign(buffer, static_cast<size_t>(got));
    return text;
}

static void reads(const std::string& folder)
{
    std::string path = folder + "/read.txt";
    std::string out = "left over";
    errno = 0;
    CHECK(!readFile(folder + "/none.txt", out, 100) && errno == ENOENT && out.empty());
    out = "left over";
    CHECK(!readFile(folder, out, 100) && errno == EISDIR && out.empty());

    CHECK(writeFile(path, ""));
    out = "left over";
    CHECK(readFile(path, out, 100) && out.empty());

    CHECK(writeFile(path, "twelve bytes"));
    CHECK(readFile(path, out, 12) && out == "twelve bytes");
    CHECK(!readFile(path, out, 11) && errno == EFBIG && out.empty());

    std::string big(200000, 'x');
    big[0] = 'a';
    big[199999] = 'z';
    CHECK(writeFile(path, big));
    CHECK(readFile(path, out, big.size()) && out == big);
    std::vector<uint8_t> bytes;
    CHECK(readFile(path, bytes, big.size()) && bytes.size() == big.size() && bytes.front() == 'a' && bytes.back() == 'z');
    CHECK(!readFile(path, bytes, 1000) && errno == EFBIG && bytes.empty());

    // A file of several MiB is one read, and so is one under 64 KiB.
    std::string huge(3 << 20, 'y');
    huge.back() = 'z';
    CHECK(writeFile(path, huge));
    readCalls = 0;
    CHECK(readFile(path, bytes, huge.size()) && bytes.size() == huge.size() && bytes.back() == 'z');
    CHECK(readCalls == 1);
    CHECK(writeFile(path, big.substr(0, 60000)));
    readCalls = 0;
    CHECK(readFile(path, out, big.size()) && out == big.substr(0, 60000));
    CHECK(readCalls == 1);
    CHECK(writeFile(path, big));

    // Reads that come back short mid-file, the way fread loops over them.
    readStep = 1000;
    CHECK(readFile(path, out, big.size()) && out == big);
    char head[2500];
    CHECK(readFileUpTo(path, head, sizeof(head)) == static_cast<ssize_t>(sizeof(head)) && head[0] == 'a' && head[2499] == 'x');
    readStep = 0;
    ::remove(path.c_str());
}

static void inPlace(const std::string& folder)
{
    std::string path = folder + "/cache.bin";
    CHECK(writeFile(path, "a longer first version"));
    CHECK(writeFile(path, "short") && slurp(path) == "short");
    CHECK(!exists(path + ".part") && !exists(path + ".new"));

    // Writes that go down a few bytes at a time still land whole.
    writeStep = 3;
    writeBudget = 1000;
    CHECK(writeFile(path, "in small pieces") && slurp(path) == "in small pieces");

    // A write that stops partway removes what it put down.
    writeBudget = 4;
    CHECK(!writeFile(path, "cut off partway"));
    CHECK(!exists(path));
    writeStep = 0;

    CHECK(!writeFile(folder + "/none/cache.bin", "x"));
}

static void options(const std::string& folder)
{
    std::string path = folder + "/calibration.txt";
    AtomicOptions dotNew { ".new", false };
    AtomicOptions synced { ".new", true };

    renameMode = 0;
    events.clear();
    CHECK(writeFileAtomic(path, "one", dotNew) && slurp(path) == "one" && !exists(path + ".new") && !exists(path + ".part"));
    CHECK(events.size() == 1 && events[0] == "rename " + path + ".new");

    events.clear();
    CHECK(writeFileAtomic(path, "two", synced) && slurp(path) == "two");
    CHECK(events.size() == 2 && events[0] == "fsync" && events[1] == "rename " + path + ".new");

    events.clear();
    CHECK(writeFileAtomic(path, "plain") && slurp(path) == "plain" && !exists(path + ".part"));
    CHECK(events.size() == 1 && events[0] == "rename " + path + ".part");

    // A failed fsync is a failed save: the temp file goes and the old file stays.
    failSync = true;
    CHECK(!writeFileAtomic(path, "unsynced", synced));
    failSync = false;
    CHECK(slurp(path) == "plain" && !exists(path + ".new"));

    // A failed write keeps the old file and leaves no temp file.
    writeStep = 2;
    writeBudget = 3;
    CHECK(!writeFileAtomic(path, "too long to land", synced));
    writeStep = 0;
    CHECK(slurp(path) == "plain" && !exists(path + ".new"));

    // A card that won't rename over a file: the old one goes, then the rename.
    renameMode = 1;
    CHECK(writeFileAtomic(path, "card", synced) && slurp(path) == "card" && !exists(path + ".new"));

    // A rename that never works leaves the whole .new, which the reader and the start-up recovery
    // both take.
    renameMode = 2;
    CHECK(!writeFileAtomic(path, "stuck", synced));
    renameMode = 0;
    CHECK(!exists(path) && exists(path + ".new"));
    CHECK(atomicReadPath(path, dotNew) == path + ".new" && slurp(atomicReadPath(path, dotNew)) == "stuck");
    CHECK(atomicReadPath(path) == path);
    CHECK(Biscotti::recoverAndPurgeReplacementFiles(folder, { "calibration.txt.new" }) == 0);
    CHECK(slurp(path) == "stuck" && !exists(path + ".new"));
    ::remove(path.c_str());
}

static void noStdio(const std::string& folder)
{
    std::string path = folder + "/stdio.txt";
    renameMode = 1;
    watching = true;
    stdioCalls = 0;
    std::string out;
    std::vector<uint8_t> bytes;
    bool ok = writeFile(path, "in place") && readFile(path, out, 100) && out == "in place";
    ok = ok && writeFileAtomic(path, "atomic", AtomicOptions { ".new", true }) && readFile(path, bytes, 100) && bytes.size() == 6;
    ok = ok && atomicReadPath(path, AtomicOptions { ".new", true }) == path;
    ok = ok && !readFile(folder + "/none.txt", out, 100) && !readFile(folder, out, 100) && !readFile(path, out, 1);
    watching = false;
    renameMode = 0;
    CHECK(ok);
    CHECK(stdioCalls == 0);
    if (stdioCalls)
        std::printf("     (%d FILE* calls)\n", stdioCalls);
    ::remove(path.c_str());
}

int main()
{
    std::string folder = std::string(getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp") + "/card-file-XXXXXX";
    if (!mkdtemp(folder.data()))
        return 1;
    reads(folder);
    inPlace(folder);
    options(folder);
    noStdio(folder);
    rmdir(folder.c_str());
    if (failures) {
        std::printf("card-file-test: %d failed\n", failures);
        return 1;
    }
    std::printf("card-file-test: all passed\n");
    return 0;
}
