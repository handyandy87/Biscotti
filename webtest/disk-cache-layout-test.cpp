// Checks the disk cache's layout on a real folder: entry names, the entry file's header area,
// index.dat, moving an old flat cache aside and the cleanup that deletes it a turn at a time:
//
//   disk-cache-layout-test
//
// Prints what the index and the move took on this machine. Exits 1 on any failure.

#include "DiskCacheLayoutWiiU.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <fcntl.h>
#include <set>

namespace {

unsigned failures = 0;

void check(bool ok, const char* what)
{
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

double millisecondsSince(std::chrono::steady_clock::time_point start)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

bool exists(const std::string& path)
{
    struct stat info;
    return !::stat(path.c_str(), &info);
}

void writeFile(const std::string& path, size_t bytes)
{
    int file = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
    std::string data(bytes, 'x');
    if (file < 0 || ::write(file, data.data(), data.size()) != ssize_t(data.size()))
        check(false, "a test file writes");
    if (file >= 0)
        ::close(file);
}

unsigned countFiles(const std::string& path)
{
    unsigned count = 0;
    if (auto* dir = ::opendir(path.c_str())) {
        while (auto* item = ::readdir(dir)) {
            if (std::strcmp(item->d_name, ".") && std::strcmp(item->d_name, ".."))
                ++count;
        }
        ::closedir(dir);
    }
    return count;
}

// An old build's cache: a .header and a .content per entry with 32 hex digit names, and its index.
void makeFlatCache(const std::string& folder, unsigned entries)
{
    WebCore::diskCacheMakeFolders(folder);
    for (unsigned i = 0; i < entries; ++i) {
        char name[40];
        std::snprintf(name, sizeof(name), "%032x", i * 2654435761u);
        writeFile(folder + '/' + name + ".header", 600);
        writeFile(folder + '/' + name + ".content", 2000);
    }
    writeFile(folder + "/index.dat", 1000);
}

// Runs a cleanup to the end. False if a turn deleted or read more than a turn may.
bool runCleanup(WebCore::DiskCacheCleanup& cleanup, unsigned& turns)
{
    bool withinTurn = true;
    turns = 0;
    while (true) {
        unsigned removed = cleanup.removed();
        unsigned looked = cleanup.looked();
        if (!cleanup.turn())
            break;
        ++turns;
        if (cleanup.removed() - removed > WebCore::DiskCacheCleanup::deletesPerTurn
            || cleanup.looked() - looked > WebCore::DiskCacheCleanup::namesPerTurn)
            withinTurn = false;
    }
    return withinTurn;
}

std::string removeTree(const std::string& path)
{
    WebCore::DiskCacheCleanup cleanup(path + "/none", path, false, [](const std::string&) { return false; });
    unsigned turns;
    runCleanup(cleanup, turns);
    return path;
}

} // namespace

int main()
{
    using namespace WebCore;

    check(diskCacheBucketCount(nullptr) == 16, "no setting gives 16 folders");
    check(diskCacheBucketCount("1") == 1, "1 puts entries in the cache folder");
    check(diskCacheBucketCount("256") == 256, "256 gives 256 folders");
    check(diskCacheBucketCount("4") == 16, "a count that isn't 1, 16 or 256 gives the default");
    check(diskCacheBucketCount("16x") == 16, "a setting that isn't a number gives the default");

    const uint8_t digest[5] = { 0xab, 0xcd, 0xef, 0x01, 0x23 };
    check(diskCacheEntryName(digest, 16, 0) == "A/BCDEF012.0", "16 folders take the first digit for the folder");
    check(diskCacheEntryName(digest, 256, 3) == "AB/CDEF0123.3", "256 folders take two");
    check(diskCacheEntryName(digest, 1, 9) == "ABCDEF01.9", "1 folder takes none");
    check(diskCacheIsEntryName("A/BCDEF012.0") && diskCacheIsEntryName("AB/CDEF0123.3") && diskCacheIsEntryName("ABCDEF01.9"),
        "every layout's names read back");
    check(!diskCacheIsEntryName("a/bcdef012.0"), "lowercase isn't a name the cache makes");
    check(!diskCacheIsEntryName("ABC/CDEF0123.3") && !diskCacheIsEntryName("A/BCDEF01.0") && !diskCacheIsEntryName("A/BCDEF012.x"),
        "names that aren't 8.3 entry names don't read");
    check(!diskCacheIsEntryName("../BCDEF012.0") && !diskCacheIsEntryName("/BCDEF012.0"), "a name can't leave the cache folder");
    check(diskCacheIsBucketName("F") && diskCacheIsBucketName("0F") && !diskCacheIsBucketName("G") && !diskCacheIsBucketName("100"),
        "bucket folder names");

    std::string header = "Content-Type: image/jpeg\nETag: \"abc\"\n";
    uint32_t area = diskCacheHeaderArea(header.size());
    check(area == 512, "a short header gets 512 bytes");
    check(diskCacheHeaderArea(600) == 1024, "a thumbnail's 600 byte header gets 1,024 with room to grow");
    check(diskCacheHeaderArea(257) == 1024 && diskCacheHeaderArea(256) == 512, "the area keeps 256 bytes spare");
    auto block = diskCacheHeaderBlock(header, area);
    check(block.size() == diskCacheEntryPrefixSize + area, "the block is the prefix and the area");
    auto read = diskCacheHeaderAreaOf(reinterpret_cast<const uint8_t*>(block.data()), block.size());
    check(read && *read == area, "the area's length reads back");
    check(block.compare(diskCacheEntryPrefixSize, header.size(), header) == 0, "the header follows the prefix");
    check(block.find_first_not_of('\n', diskCacheEntryPrefixSize + header.size()) == std::string::npos, "the rest of the area is newlines");
    check(!diskCacheHeaderAreaOf(reinterpret_cast<const uint8_t*>("Content-Type: x\n"), 16), "a file without the prefix isn't an entry");
    check(!diskCacheHeaderAreaOf(reinterpret_cast<const uint8_t*>("CCE1"), 4), "a short file isn't an entry");
    const uint8_t huge[8] = { 'C', 'C', 'E', '1', 0x7f, 0, 0, 0 };
    check(!diskCacheHeaderAreaOf(huge, 8), "an area past 1 MiB isn't believed");

    check(diskCacheIndexState("cache3 open") == DiskCacheIndexState::Open, "an open index");
    check(diskCacheIndexState("cache3 closed") == DiskCacheIndexState::Closed, "a closed index");
    check(diskCacheIndexState("cache2 closed") == DiskCacheIndexState::Other, "an index from before the end mark");
    check(diskCacheIndexState("https://example.com/a.js\t100\t5\t1") == DiskCacheIndexState::Other, "an older build's index");

    check(diskCacheIndexMayList(false, false, false) && diskCacheIndexMayList(false, false, true), "an entry whose writes went out is listed");
    check(diskCacheIndexMayList(false, true, false), "one with writes queued is listed while the app runs, since they go out first");
    check(!diskCacheIndexMayList(false, true, true), "one with writes still queued at exit isn't, since they may never go out");
    check(!diskCacheIndexMayList(true, false, false) && !diskCacheIndexMayList(true, false, true), "one whose write failed never is");

    // 1,024 entries written out and read back.
    std::string text = diskCacheIndexFirstLine(false);
    std::vector<DiskCacheIndexLine> lines;
    for (unsigned i = 0; i < 1024; ++i) {
        DiskCacheIndexLine line;
        line.url = "https://static-cdn.jtvnw.net/previews-ttv/live_user_channel" + std::to_string(i) + "-440x248.jpg";
        line.size = 30000 + i;
        line.expires = 1790000000.5 + i;
        line.stored = i % 7 ? 1789990000.25 + i : std::numeric_limits<double>::quiet_NaN();
        uint8_t bytes[5] = { uint8_t(i), uint8_t(i >> 8), 1, 2, 3 };
        line.name = diskCacheEntryName(bytes, 16, 0);
        lines.push_back(line);
    }
    auto start = std::chrono::steady_clock::now();
    for (auto& line : lines)
        diskCacheAppendIndexLine(text, line);
    double built = millisecondsSince(start);
    start = std::chrono::steady_clock::now();
    auto index = diskCacheReadIndex(text, 1024);
    double parsed = millisecondsSince(start);
    check(index.state == DiskCacheIndexState::Closed, "the state reads back");
    check(index.entries.size() == 1024 && !index.leftOut, "every entry reads back");
    bool same = index.entries.size() == lines.size();
    for (size_t i = 0; same && i < lines.size(); ++i) {
        auto& a = index.entries[i];
        auto& b = lines[i];
        same = a.url == b.url && a.size == b.size && a.expires == b.expires && a.name == b.name
            && (std::isnan(b.stored) ? std::isnan(a.stored) : a.stored == b.stored);
    }
    check(same, "each entry's fields read back the same, in order");
    std::printf("index of 1,024 entries: %zu bytes, built in %.2f ms, read in %.2f ms\n", text.size(), built, parsed);

    auto capped = diskCacheReadIndex(text, 150);
    check(capped.entries.size() == 150 && capped.leftOut == 874, "the entry limit stops the read and counts what's left");
    check(capped.entries.back().url == lines[149].url, "the most recently used ones are the ones kept");
    std::string small = diskCacheIndexFirstLine(true);
    for (unsigned i = 0; i < 150; ++i)
        diskCacheAppendIndexLine(small, lines[i]);
    start = std::chrono::steady_clock::now();
    auto smallIndex = diskCacheReadIndex(small, 150);
    std::printf("index of 150 entries: %zu bytes, read in %.2f ms\n", small.size(), millisecondsSince(start));
    check(smallIndex.state == DiskCacheIndexState::Open && smallIndex.entries.size() == 150, "an open index of 150");

    std::string messy = diskCacheIndexFirstLine(false);
    diskCacheAppendIndexLine(messy, lines[0]);
    messy += "https://example.com/old\t100\t5\t1\n";
    messy += "https://example.com/name\t100\t5\t1\t../../index.dat\n";
    diskCacheAppendIndexLine(messy, lines[0]);
    auto renamed = lines[1];
    renamed.name = lines[0].name;
    diskCacheAppendIndexLine(messy, renamed);
    messy += "\n";
    diskCacheAppendIndexLine(messy, lines[2]);
    auto messyIndex = diskCacheReadIndex(messy, 150);
    check(messyIndex.entries.size() == 2 && messyIndex.leftOut == 4,
        "short lines, bad names, a repeated URL and a repeated name are left out");
    check(diskCacheReadIndex("https://example.com/a\t1\t2\t3\n", 150).entries.empty(), "an older build's index gives nothing");
    check(diskCacheReadIndex("", 150).state == DiskCacheIndexState::Other, "an empty file isn't an index");

    char base[] = "/tmp/disk-cache-layout-test-XXXXXX";
    if (!::mkdtemp(base)) {
        std::fprintf(stderr, "FAIL: no temporary folder\n");
        return 1;
    }
    std::string data = base;
    std::string folder = data + "/Cache";
    std::string trash = data + "/Cache-trash";

    // The slow cache from the console: 705 entries, 1,410 files and index.dat.
    makeFlatCache(folder, 705);
    start = std::chrono::steady_clock::now();
    auto moved = diskCacheMoveAside(folder, trash);
    double moveMs = millisecondsSince(start);
    check(moved == DiskCacheMoveResult::Moved, "the old folder moves");
    check(exists(folder) && !countFiles(folder), "the cache folder is there again, empty");
    check(countFiles(trash + "/1") == 1411, "every old file is in the trash");
    std::printf("moving 1,411 files aside: %.2f ms\n", moveMs);

    makeFlatCache(folder, 10);
    check(diskCacheMoveAside(folder, trash) == DiskCacheMoveResult::Moved && countFiles(trash + "/2") == 21,
        "a second move takes the next number while the first is still there");
    check(diskCacheMoveAside(data + "/Missing", data + "/Missing-trash") == DiskCacheMoveResult::Missing && exists(data + "/Missing"),
        "a folder that isn't there yet is made");

    // A cache of this layout that lost its index goes aside whole, buckets and all.
    writeFile(folder + "/index.dat", 10);
    diskCacheMakeFolders(folder + "/A");
    writeFile(folder + "/A/BCDEF012.0", 100);
    check(diskCacheMoveAside(folder, trash) == DiskCacheMoveResult::Moved && exists(trash + "/3/A/BCDEF012.0"), "buckets move with it");

    DiskCacheCleanup cleanup(folder, trash, false, [](const std::string&) { return false; });
    unsigned turns;
    bool withinTurn = runCleanup(cleanup, turns);
    check(withinTurn, "no turn deletes more than 8 files or reads more than 32 names");
    check(!exists(trash), "the trash is gone");
    check(cleanup.removed() == 1411 + 21 + 2 && cleanup.foldersRemoved() == 5, "every file and folder in it went");
    check(exists(folder), "the cache folder stays");
    std::printf("trash of 1,434 files and 5 folders: %u turns, %u names read\n", turns, cleanup.looked());

    DiskCacheCleanup nothing(folder, trash, false, [](const std::string&) { return false; });
    check(nothing.turn() && !nothing.turn(), "no trash is one turn");

    // A cache whose last run ended without saving: 16 buckets of listed and unlisted entries.
    std::set<std::string> listed;
    std::set<std::string> unlisted;
    for (unsigned i = 0; i < 200; ++i) {
        uint8_t bytes[5] = { uint8_t(i * 37), uint8_t(i), 9, 9, 9 };
        auto name = diskCacheEntryName(bytes, 16, 0);
        diskCacheMakeFolders(folder + '/' + name.substr(0, name.find('/')));
        writeFile(folder + '/' + name, 50);
        (i % 4 ? listed : unlisted).insert(name);
    }
    uint8_t flatBytes[5] = { 1, 2, 3, 4, 5 };
    auto flatName = diskCacheEntryName(flatBytes, 1, 0);
    writeFile(folder + '/' + flatName, 50);
    unlisted.insert(flatName);
    writeFile(folder + "/0123456789abcdef0123456789abcdef.header", 50);
    writeFile(folder + "/index.dat", 50);
    writeFile(folder + "/index.dat.new", 50);
    diskCacheMakeFolders(folder + "/Other");
    for (const char* store : { "IndexedDB", "Application", "CacheStorage" }) {
        diskCacheMakeFolders(folder + '/' + store + "/site");
        writeFile(folder + '/' + store + "/site/database", 100);
    }
    std::string madeLater = *unlisted.begin();
    DiskCacheCleanup sweep(folder, trash, true, [&](const std::string& name) {
        return listed.count(name) || name == madeLater;
    });
    withinTurn = runCleanup(sweep, turns);
    check(withinTurn, "no sweep turn deletes more than 8 files or reads more than 32 names");
    check(sweep.swept(), "the sweep says it went through every folder");
    bool listedStay = true;
    for (auto& name : listed)
        listedStay = listedStay && exists(folder + '/' + name);
    check(listedStay, "listed entries stay");
    bool unlistedGo = true;
    for (auto& name : unlisted) {
        if (name != madeLater)
            unlistedGo = unlistedGo && !exists(folder + '/' + name);
    }
    check(unlistedGo, "unlisted entries go, the ones in the cache folder itself too");
    check(exists(folder + '/' + madeLater), "an entry made since the start stays");
    check(!exists(folder + "/0123456789abcdef0123456789abcdef.header"), "an older build's file in the folder goes");
    check(exists(folder + "/index.dat") && exists(folder + "/index.dat.new") && exists(folder + "/Other"),
        "the index and anything that isn't the cache's stay");
    for (const char* store : { "IndexedDB", "Application", "CacheStorage" })
        check(exists(folder + '/' + store + "/site/database"), "HTTP cleanup leaves web stores in place");
    std::printf("sweep of 16 folders, 201 entries, %zu unlisted: %u turns\n", unlisted.size() - 1, turns);

    removeTree(data);
    check(!exists(data), "the test folder is gone");

    if (failures) {
        std::fprintf(stderr, "%u failures\n", failures);
        return 1;
    }
    std::printf("disk-cache-layout-test passed\n");
    return 0;
}
