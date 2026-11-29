// Checks the disk cache's reads of fresh entries: the headers index.dat keeps for each entry, and
// the body read on a thread of its own. Also what a 304 does with a body that won't read. Counts the file calls each thread makes through a stand-in
// for open, read, fstat and close, the way a page that reuses its cached files makes them:
//
//   disk-cache-reader-test
//
// Exits 1 on any failure.

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

// The thread whose calls count as the engine thread's.
std::thread::id engineThread;
std::atomic<unsigned> engineCalls { 0 };
std::atomic<unsigned> otherCalls { 0 };

void count()
{
    if (std::this_thread::get_id() == engineThread)
        ++engineCalls;
    else
        ++otherCalls;
}

}

int countedOpen(const char* path, int flags, ...)
{
    count();
    return open(path, flags);
}

ssize_t countedRead(int file, void* buffer, size_t length)
{
    count();
    return read(file, buffer, length);
}

int countedFstat(int file, struct stat* info)
{
    count();
    return fstat(file, info);
}

int countedClose(int file)
{
    count();
    return close(file);
}

#define open countedOpen
#define read countedRead
#define fstat countedFstat
#define close countedClose
#include "DiskCacheLayoutWiiU.h"
#undef open
#undef read
#undef fstat
#undef close
#include "DiskCacheFreshWiiU.h"

using namespace WebCore;

namespace {

unsigned failures = 0;

void check(bool ok, const char* what)
{
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

const char* headerText = "Content-Type: image/jpeg\nCache-Control: max-age=86400\nETag: \"a\\b\tc\"\nDate: Wed, 30 Sep 2026 12:00:00 GMT\n";

// Writes a whole entry file and returns its length without the end mark, what index.dat keeps.
uint64_t writeEntry(const std::string& path, std::string_view header, const std::string& body)
{
    auto block = diskCacheHeaderBlock(header, diskCacheHeaderArea(header.size()));
    auto mark = diskCacheEndMark(body.size());
    FILE* file = std::fopen(path.c_str(), "wb");
    std::fwrite(block.data(), 1, block.size(), file);
    std::fwrite(body.data(), 1, body.size(), file);
    std::fwrite(mark.data(), 1, mark.size(), file);
    std::fclose(file);
    return block.size() + body.size();
}

std::string readAll(const std::string& path)
{
    std::string text;
    FILE* file = std::fopen(path.c_str(), "rb");
    char chunk[4096];
    size_t got;
    while (file && (got = std::fread(chunk, 1, sizeof(chunk), file)))
        text.append(chunk, got);
    if (file)
        std::fclose(file);
    return text;
}

void writeAll(const std::string& path, const std::string& text)
{
    FILE* file = std::fopen(path.c_str(), "wb");
    std::fwrite(text.data(), 1, text.size(), file);
    std::fclose(file);
}

bool bodyIs(const std::string& path, uint64_t length, const std::string& want)
{
    std::vector<uint8_t> body;
    return diskCacheReadBody(path.c_str(), body, length) && std::string(body.begin(), body.end()) == want;
}

// A body cut short by a crash, or a file written again after index.dat was saved, isn't read as the
// entry index.dat lists.
void checkEndMark(const std::string& folder)
{
    std::string path = folder + "/mark.0";
    std::string body(5000, 'b');
    uint64_t length = writeEntry(path, headerText, body);
    check(readAll(path).size() == length + diskCacheEndMarkSize, "the end mark is 8 bytes after the body");
    check(bodyIs(path, length, body), "a whole entry reads");
    check(!bodyIs(path, length + 1, body) && !bodyIs(path, length - 1, body), "a size index.dat doesn't have doesn't read");

    // A crash halfway through the body: the file has the header and half of it.
    std::string whole = readAll(path);
    writeAll(path, whole.substr(0, length - body.size() / 2));
    check(!bodyIs(path, length - body.size() / 2, body.substr(0, body.size() / 2)), "half a body doesn't read, whatever size is asked for");
    check(!bodyIs(path, length, body), "half a body doesn't read as the whole one");

    // The body all out but not its end mark.
    writeAll(path, whole.substr(0, length));
    check(!bodyIs(path, length, body), "a body with no end mark doesn't read");
    writeAll(path, whole.substr(0, whole.size() - 1));
    check(!bodyIs(path, length, body), "a cut-off end mark doesn't read");

    // A new answer for the same URL written whole after the last index save, which has the old size.
    std::string newer(4000, 'n');
    uint64_t newerLength = writeEntry(path, headerText, newer);
    check(!bodyIs(path, length, newer), "a file written again after the index save doesn't read");
    check(bodyIs(path, newerLength, newer), "it reads at its own size");

    // A header area that grew after a 304: the body and its mark move along, and the size grows with
    // the area.
    std::string longer = std::string(headerText) + "X-Grown: " + std::string(700, 'g') + "\n";
    auto grown = diskCacheHeaderBlock(longer, diskCacheHeaderArea(longer.size()));
    writeAll(path, grown + readAll(path).substr(newerLength - newer.size()));
    check(bodyIs(path, grown.size() + newer.size(), newer), "a grown header area keeps the body whole");
}

void checkIndexLines()
{
    DiskCacheIndexLine line;
    line.url = "https://example.com/a.jpg";
    line.size = 1234;
    line.expires = 1.8e9;
    line.stored = 1.79e9;
    line.name = "A/0123ABCD.0";
    line.area = diskCacheHeaderArea(std::strlen(headerText));
    line.headers = headerText;
    std::string index = diskCacheIndexFirstLine(false);
    diskCacheAppendIndexLine(index, line);
    check(std::count(index.begin(), index.end(), '\n') == 2, "a line with headers stays one line");

    auto read = diskCacheReadIndex(index, 150);
    check(read.entries.size() == 1, "the line with headers reads back");
    if (read.entries.size() == 1) {
        check(read.entries[0].headers == headerText, "the headers come back the same, tab and backslash included");
        check(read.entries[0].area == line.area, "the header area comes back");
        check(read.entries[0].name == line.name, "the name comes back");
    }

    // A line from the last build, five fields, still loads, and its headers come off the card.
    std::string old = "cache3 closed\nhttps://example.com/b.css\t10\t1.8e9\t-1\tB/0123ABCD.0\n";
    read = diskCacheReadIndex(old, 150);
    check(read.entries.size() == 1 && !read.entries[0].area && read.entries[0].headers.empty(), "a five-field line loads with no headers");

    // Headers that don't read, or don't fit their area, leave the entry and drop the headers.
    std::string bad = "cache3 closed\nhttps://example.com/c\t10\t1.8e9\t-1\tC/0123ABCD.0\t512\tName: x\\q\n"
        "https://example.com/d\t10\t1.8e9\t-1\tD/0123ABCD.0\t4\tName: too long\\n\n"
        "https://example.com/e\t10\t1.8e9\t-1\tE/0123ABCD.0\t512\n";
    read = diskCacheReadIndex(bad, 150);
    check(read.entries.size() == 2, "bad headers keep the entry, six fields drop the line");
    for (auto& entry : read.entries)
        check(!entry.area && entry.headers.empty(), "bad headers aren't kept");

    // The budget: one entry's headers at most 4 KiB, all of them at most 512 KiB.
    size_t left = diskCacheIndexHeaderBudget;
    check(!diskCacheIndexTakesHeaders(diskCacheIndexMostHeaders + 1, left), "headers over 4 KiB stay on the card");
    unsigned taken = 0;
    while (diskCacheIndexTakesHeaders(1000, left))
        ++taken;
    check(taken == diskCacheIndexHeaderBudget / 1000, "the budget stops at 512 KiB");
}

void checkReads(const std::string& folder)
{
    // A long header takes a second read, and a cut-off file isn't an entry.
    std::string longHeader;
    while (longHeader.size() < 6000)
        longHeader += "X-Padding: " + std::string(80, 'p') + "\n";
    writeEntry(folder + "/long.0", longHeader, "body");
    uint32_t area = 0;
    std::string headers;
    check(diskCacheReadHeaderArea((folder + "/long.0").c_str(), area, headers) && headers == longHeader, "a long header reads whole");
    uint64_t length = diskCacheEntryPrefixSize + diskCacheHeaderArea(longHeader.size()) + 4;
    check(bodyIs(folder + "/long.0", length, "body"), "the body after a long header");
    ::truncate((folder + "/long.0").c_str(), 100);
    check(!diskCacheReadHeaderArea((folder + "/long.0").c_str(), area, headers), "a cut-off header area doesn't read");
    std::vector<uint8_t> body;
    check(!diskCacheReadBody((folder + "/long.0").c_str(), body, length), "a cut-off file has no body");
    check(!diskCacheReadBody((folder + "/missing.0").c_str(), body, length), "a missing file has no body");

    // A file that grew past its entry isn't read whole to find out.
    struct Counting {
        std::vector<uint8_t> bytes;
        size_t largest { 0 };
        void resize(size_t size)
        {
            largest = std::max(largest, size);
            bytes.resize(size);
        }
        uint8_t& operator[](size_t index) { return bytes[index]; }
    } counting;
    writeEntry(folder + "/grown.0", "A: b\n", std::string(2 * 1024 * 1024, 'g'));
    check(!diskCacheReadBody((folder + "/grown.0").c_str(), counting, 100), "a file longer than its entry has no body");
    check(counting.largest < 4096, "and it isn't taken into memory");
}

// A 304 asks whether the body is still on the card before it answers: a file missing, cut short or
// grown isn't, and a pack shorter than the record's end isn't.
void checkBodyOnCard(const std::string& folder)
{
    auto path = folder + "/oncard.0";
    uint64_t length = writeEntry(path, "A: b\n", "body");
    check(diskCacheBodyOnCard(path.c_str(), length), "a whole file is on the card");
    check(!diskCacheBodyOnCard((folder + "/gone.0").c_str(), length), "a file whose write never went out isn't");
    ::truncate(path.c_str(), off_t(length));
    check(!diskCacheBodyOnCard(path.c_str(), length), "a file without its end mark isn't");
    writeEntry(path, "A: b\n", "body and more");
    check(!diskCacheBodyOnCard(path.c_str(), length), "a file longer than its entry isn't");
    check(diskCacheBodyOnCard(path.c_str(), length, uint64_t(9)), "a pack long enough for the record is");
    check(!diskCacheBodyOnCard(path.c_str(), length, uint64_t(10)), "a pack that ends before the record isn't");
}

void checkCounts(const std::string& folder)
{
    constexpr unsigned entries = 40;
    constexpr unsigned uses = 3;
    std::vector<std::string> paths;
    std::vector<std::string> bodies;
    std::vector<uint64_t> lengths;
    std::string index = diskCacheIndexFirstLine(false);
    for (unsigned i = 0; i < entries; ++i) {
        char name[32];
        std::snprintf(name, sizeof(name), "/%08X.0", i);
        paths.push_back(folder + name);
        bodies.push_back(std::string(20000 + i * 97, char('a' + i % 26)));
        lengths.push_back(writeEntry(paths.back(), headerText, bodies.back()));
        DiskCacheIndexLine line;
        line.url = "https://example.com/" + std::to_string(i);
        line.size = lengths.back();
        line.expires = 1.8e9;
        line.stored = 1.79e9;
        line.name = std::string(name + 1);
        line.area = diskCacheHeaderArea(std::strlen(headerText));
        line.headers = headerText;
        diskCacheAppendIndexLine(index, line);
    }

    // Before: the first use of each entry reads its header area and every use reads its body, all on
    // the engine thread.
    engineThread = std::this_thread::get_id();
    engineCalls = 0;
    otherCalls = 0;
    bool same = true;
    for (unsigned use = 0; use < uses; ++use) {
        for (unsigned i = 0; i < entries; ++i) {
            uint32_t area;
            std::string headers;
            if (!use)
                same = diskCacheReadHeaderArea(paths[i].c_str(), area, headers) && headers == headerText && same;
            std::vector<uint8_t> body;
            same = diskCacheReadBody(paths[i].c_str(), body, lengths[i]) && std::string(body.begin(), body.end()) == bodies[i] && same;
        }
    }
    check(same, "the engine thread's reads give the right headers and bodies");
    unsigned before = engineCalls;

    // After: the headers come with the index, one read at the start, and the bodies come off the
    // card on the reader thread.
    engineCalls = 0;
    otherCalls = 0;
    auto loaded = diskCacheReadIndex(index, 150);
    check(loaded.entries.size() == entries, "every entry loads from the index");
    for (auto& line : loaded.entries)
        same = line.headers == headerText && same;
    for (unsigned use = 0; use < uses; ++use) {
        std::vector<std::vector<uint8_t>> read(entries);
        std::vector<bool> ok(entries);
        std::thread reader([&] {
            for (unsigned i = 0; i < entries; ++i)
                ok[i] = diskCacheReadBody(paths[i].c_str(), read[i], lengths[i]);
        });
        reader.join();
        for (unsigned i = 0; i < entries; ++i)
            same = ok[i] && std::string(read[i].begin(), read[i].end()) == bodies[i] && same;
    }
    check(same, "the index's headers and the reader's bodies are the same");
    check(!engineCalls, "the engine thread makes no file calls for fresh entries");
    check(before == entries * (3 + 4 * uses), "before, 3 calls for the header and 4 a body");
    check(otherCalls == entries * 4 * uses, "the reader makes 4 calls a body");
    std::printf("%u entries used %u times: engine thread %u file calls before, %u now; reader thread %u\n", entries, uses, before,
        engineCalls.load(), otherCalls.load());
}

// A 304 whose headers outgrow the entry's header area makes the entry longer at once and the file
// longer only when the writer moves the body. A stat before the 304's headers count passes and a
// read after them fails, so the body has to come off the card before them.
void checkNotModified(const std::string& folder)
{
    auto path = folder + "/revalidated.0";
    uint64_t before = writeEntry(path, "A: b\n", "body");
    std::string grown = "A: b\nX-Long: " + std::string(600, 'x') + "\n";
    uint64_t after = before + diskCacheHeaderArea(grown.size()) - diskCacheHeaderArea(5);
    check(after > before, "the 304's headers need a bigger header area");
    check(diskCacheBodyOnCard(path.c_str(), before) && bodyIs(path, before, "body"), "the body reads before the 304's headers count");
    check(!bodyIs(path, after, "body"), "and not at the grown length before the writer moves it");
    check(diskCacheBodyProblem(path.c_str(), after).find("the index needs") != std::string::npos, "the log line gives both lengths");
    writeEntry(path, grown, "body");
    check(bodyIs(path, after, "body"), "the moved body reads at the grown length");

    check(diskCacheBodyProblem((folder + "/nothing.0").c_str(), before) == "no file", "a missing file says so");
    auto marked = folder + "/marked.0";
    uint64_t length = writeEntry(marked, "A: b\n", "body");
    int file = ::open(marked.c_str(), O_WRONLY);
    check(file >= 0 && ::pwrite(file, "XXXXXXXX", 8, off_t(length)) == 8, "the end mark gets written over");
    if (file >= 0)
        ::close(file);
    check(!bodyIs(marked, length, "body") && diskCacheBodyProblem(marked.c_str(), length) == "the end mark or header area is wrong",
        "a file of the right length with a wrong end mark says so");
    check(diskCacheBodyProblem(marked.c_str(), length, uint64_t(100)).find("the pack is") == 0, "a pack that ends too soon says so");

    check(diskCacheLostBody(true, false) == DiskCacheLostBody::LoadAgain, "the cache's validators load again");
    check(diskCacheLostBody(true, true) == DiskCacheLostBody::Fail, "a second lost body fails");
    check(diskCacheLostBody(false, false) == DiskCacheLostBody::PassOn && diskCacheLostBody(false, true) == DiskCacheLostBody::PassOn,
        "the page's own validators get the 304");
    // A server that answers 304 every time, with a body that never reads.
    bool loadedAgain = false;
    unsigned loads = 1;
    auto action = DiskCacheLostBody::LoadAgain;
    for (unsigned answer = 0; answer < 10; ++answer) {
        action = diskCacheLostBody(true, loadedAgain);
        if (action != DiskCacheLostBody::LoadAgain)
            break;
        loadedAgain = true;
        ++loads;
    }
    check(loads == 2 && action == DiskCacheLostBody::Fail, "one load again, then the load fails");
}

}

int main()
{
    char folderTemplate[] = "/tmp/disk-cache-reader-test.XXXXXX";
    const char* made = mkdtemp(folderTemplate);
    if (!made) {
        std::perror("mkdtemp");
        return 1;
    }
    std::string folder = made;

    checkIndexLines();
    checkReads(folder);
    checkEndMark(folder);
    checkBodyOnCard(folder);
    checkNotModified(folder);
    checkCounts(folder);

    std::string remove = "rm -rf '" + folder + "'";
    if (std::system(remove.c_str()))
        std::fprintf(stderr, "couldn't remove %s\n", folder.c_str());
    if (failures) {
        std::fprintf(stderr, "%u failures\n", failures);
        return 1;
    }
    std::printf("disk-cache-reader-test: all passed\n");
    return 0;
}
