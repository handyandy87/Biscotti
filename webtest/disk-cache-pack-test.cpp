// Checks the disk cache's pack files on a real folder: the names, the ring that picks a pack and an
// offset, records written and read back at their offsets, a short pack, the index keeping packed
// entries past the entry limit, the sweep keeping live packs, and the "last 60 s" line:
//
//   disk-cache-pack-test
//
// Exits 1 on any failure.

#include "DiskCacheLayoutWiiU.h"
#include "DiskCachePackWiiU.h"
#include "DiskCacheStatsWiiU.h"

#include <cstdio>
#include <set>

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

// An entry file's bytes, as the cache writes one: prefix, header area, body, end mark.
std::string record(const std::string& headers, const std::string& body)
{
    auto block = diskCacheHeaderBlock(headers, diskCacheHeaderArea(headers.size()));
    return block + body + diskCacheEndMark(body.size());
}

bool writeRecord(const std::string& path, uint64_t offset, bool startsPack, const std::string& bytes, bool* shortPack = nullptr)
{
    return diskCacheWritePackRecord(path.c_str(), offset, startsPack, reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size(), shortPack);
}

void checkNames()
{
    check(diskCachePackFileName(1) == "PK000001.DAT", "pack file name");
    unsigned number = 0;
    check(diskCacheIsPackFileName("PK000042.DAT", &number) && number == 42, "pack file name parses");
    check(!diskCacheIsPackFileName("PK000000.DAT"), "pack 0 isn't a pack");
    check(!diskCacheIsPackFileName("PK00004.DAT") && !diskCacheIsPackFileName("PKA00004.DAT") && !diskCacheIsPackFileName("index.dat"), "other names aren't packs");
    check(diskCachePackEntryName(3, 4096) == "PK000003.DAT@4096", "pack entry name");
    uint64_t offset = 0;
    check(diskCacheParsePackEntryName("PK000003.DAT@4096", number, offset) && number == 3 && offset == 4096, "pack entry name parses");
    check(!diskCacheParsePackEntryName("PK000003.DAT@", number, offset), "no offset");
    check(!diskCacheParsePackEntryName("PK000003.DAT@12x", number, offset), "offset with a letter");
    check(!diskCacheParsePackEntryName("PK000003.DAT@4194304", number, offset), "offset past a pack");
    check(!diskCacheParsePackEntryName("F/0A1B2C3D.0", number, offset), "an entry file isn't packed");
    check(diskCacheIsEntryName("PK000003.DAT@0") && diskCacheIsEntryName("F/0A1B2C3D.0"), "index takes both names");
    check(!diskCacheIsEntryName("PK000003.DAT"), "a bare pack isn't an entry");
}

void checkSetting()
{
    check(!diskCachePackEnabled(nullptr) && !diskCachePackEnabled("") && !diskCachePackEnabled("0") && !diskCachePackEnabled("yes"), "packs off by default");
    check(diskCachePackEnabled("1") && diskCachePackEnabled("on"), "packs on");
}

void checkRing()
{
    DiskCachePackRing ring;
    DiskCachePackRing::Place place;
    check(!ring.place(0, place), "nothing to place");
    check(!ring.place(diskCachePackMostRecord + 1, place), "record too big");
    check(ring.place(1000, place) && place.number == 1 && !place.offset && place.startsPack && !place.drops, "first record starts pack 1");
    check(ring.place(2000, place) && place.number == 1 && place.offset == 1000 && !place.startsPack, "second record follows");
    // Fill packs until the fifth starts, which drops the first.
    unsigned started = 1;
    unsigned dropped = 0;
    while (started < diskCachePackFiles + 1) {
        check(ring.place(diskCachePackMostRecord, place), "record placed");
        if (place.startsPack) {
            ++started;
            check(place.number == started && !place.offset, "new pack at 0");
            if (place.drops)
                dropped = place.drops;
        }
        check(place.offset + diskCachePackMostRecord <= diskCachePackFileBytes, "record fits its pack");
    }
    check(dropped == 1, "the fifth pack drops the first");
    check(!ring.live(1) && ring.live(2) && ring.live(5) && !ring.live(6), "four packs live");

    DiskCachePackRing loaded;
    loaded.listed(3, 5000);
    loaded.listed(2, 9000);
    loaded.listed(3, 7000);
    check(loaded.current() == 3 && loaded.end() == 7000, "listed entries carry the ring on");
    check(loaded.place(100, place) && place.number == 3 && place.offset == 7000 && !place.startsPack, "next record after the newest");
    loaded.markBroken();
    check(loaded.place(100, place) && place.number == 4 && !place.offset && place.startsPack, "a short pack starts a new one");
}

void checkFiles(const std::string& folder)
{
    auto pack = folder + "/" + diskCachePackFileName(1);
    auto first = record("Content-Type: text/css\n", "body { color: gray }");
    auto second = record("Content-Type: image/png\nETag: \"x\"\n", std::string(3000, 'p'));
    check(writeRecord(pack, 0, true, first), "first record written");
    check(writeRecord(pack, first.size(), false, second), "second record written");

    std::string body;
    check(diskCacheReadBody(pack.c_str(), body, first.size() - diskCacheEndMarkSize, uint64_t(0)) && body == "body { color: gray }", "first body reads");
    check(diskCacheReadBody(pack.c_str(), body, second.size() - diskCacheEndMarkSize, uint64_t(first.size())) && body == std::string(3000, 'p'), "second body reads");
    check(!diskCacheReadBody(pack.c_str(), body, second.size() - diskCacheEndMarkSize + 1, uint64_t(first.size())), "wrong length doesn't read");
    check(!diskCacheReadBody(pack.c_str(), body, second.size() - diskCacheEndMarkSize, uint64_t(first.size() + 1)), "wrong offset doesn't read");
    check(!diskCacheReadBody(pack.c_str(), body, first.size() - diskCacheEndMarkSize), "the whole pack isn't one entry");

    uint32_t area = 0;
    std::string headers;
    check(diskCacheReadHeaderArea(pack.c_str(), area, headers, first.size()) && headers == "Content-Type: image/png\nETag: \"x\"\n", "second headers read");

    // A new pack over an old file of the same name starts empty.
    check(writeRecord(pack, 0, true, first), "pack made over");
    struct stat info;
    check(!::stat(pack.c_str(), &info) && uint64_t(info.st_size) == first.size(), "made over at one record");
    bool shortPack = false;
    check(!writeRecord(pack, first.size() + 10, false, second, &shortPack) && shortPack, "past the end is a short pack");
    check(!writeRecord(folder + "/" + diskCachePackFileName(2), 100, false, second, &shortPack) && shortPack, "a missing pack is short");
    ::unlink((folder + "/" + diskCachePackFileName(2)).c_str());
}

void checkIndex()
{
    std::string text = diskCacheIndexFirstLine(false);
    for (unsigned i = 0; i < 20; ++i) {
        DiskCacheIndexLine line;
        line.url = "https://example.com/file" + std::to_string(i);
        line.size = 100;
        line.stored = 5;
        char name[16];
        std::snprintf(name, sizeof(name), "%08X.0", i);
        line.name = name;
        diskCacheAppendIndexLine(text, line);
    }
    for (unsigned i = 0; i < 30; ++i) {
        DiskCacheIndexLine line;
        line.url = "https://example.com/packed" + std::to_string(i);
        line.size = 100;
        line.stored = 5;
        line.name = diskCachePackEntryName(1, i * 108);
        diskCacheAppendIndexLine(text, line);
    }
    auto index = diskCacheReadIndex(text, 16);
    unsigned packed = 0;
    for (auto& line : index.entries) {
        unsigned number;
        uint64_t offset;
        if (diskCacheParsePackEntryName(line.name, number, offset))
            ++packed;
    }
    check(index.entries.size() == 46 && packed == 30 && index.leftOut == 4, "packed entries don't count toward the entry limit");
}

void checkSweep(const std::string& folder)
{
    for (unsigned number : { 1u, 2u, 7u }) {
        auto bytes = record("A: b\n", "c");
        writeRecord(folder + "/" + diskCachePackFileName(number), 0, true, bytes);
    }
    auto trash = folder + "-trash";
    DiskCacheCleanup cleanup(folder, trash, true, [](const std::string& name) {
        unsigned number;
        if (diskCacheIsPackFileName(name, &number))
            return number >= 2;
        return true;
    });
    while (cleanup.turn()) { }
    struct stat info;
    check(::stat((folder + "/" + diskCachePackFileName(1)).c_str(), &info), "a pack below the oldest kept goes");
    check(!::stat((folder + "/" + diskCachePackFileName(2)).c_str(), &info) && !::stat((folder + "/" + diskCachePackFileName(7)).c_str(), &info), "live packs stay");
    check(cleanup.swept(), "sweep done");
}

void checkStats()
{
    DiskCacheStats stats;
    check(stats.empty(), "new stats empty");
    for (int i = 0; i < 3; ++i)
        stats.use(DiskCacheUse::Missed, "www.reddit.com");
    stats.use(DiskCacheUse::Fresh, "www.reddit.com");
    stats.use(DiskCacheUse::Revalidated, "i.redd.it");
    stats.use(DiskCacheUse::Changed, "");
    stats.stored(true);
    stats.stored(false);
    stats.evicted(DiskCacheEviction::Entries);
    stats.evicted(DiskCacheEviction::PackTurnover);
    stats.lost();
    char line[640];
    stats.format(line, sizeof(line), 60, 150, 40, 20 * 1024 * 1024);
    check(!std::strcmp(line, "disk cache: last 60 s: 1 fresh, 1 revalidated, 1 changed, 3 missed, 1 lost, 2 stored (1 in packs); "
        "evicted 1 for the entry limit, 0 for bytes, 1 by pack turnover; 150 entries (40 in packs), 20480 KiB; "
        "hosts www.reddit.com 1/0/0/3, (none) 0/0/1/0, i.redd.it 0/1/0/0"), "stats line");
    char small[32];
    int length = stats.format(small, sizeof(small), 60, 150, 40, 0);
    check(length > int(sizeof(small)) && std::strlen(small) == sizeof(small) - 1, "short buffer cut");

    DiskCacheStats many;
    for (unsigned i = 0; i < DiskCacheStats::mostHosts + 10; ++i)
        many.use(DiskCacheUse::Missed, "host" + std::to_string(i));
    many.format(line, sizeof(line), 60, 0, 0, 0);
    check(many.total().missed == DiskCacheStats::mostHosts + 10 && std::strstr(line, "(other) 0/0/0/10"), "hosts past the most go in with the rest");
}

} // namespace

int main()
{
    char folderTemplate[] = "/tmp/disk-cache-pack-test-XXXXXX";
    char* made = ::mkdtemp(folderTemplate);
    if (!made) {
        std::fprintf(stderr, "FAIL: no temporary folder\n");
        return 1;
    }
    std::string root = made;
    std::string folder = root + "/Cache";
    diskCacheMakeFolders(folder);

    checkNames();
    checkSetting();
    checkRing();
    checkFiles(folder);
    checkIndex();
    checkSweep(folder);
    checkStats();

    std::string remove = "rm -rf '" + root + "'";
    if (std::system(remove.c_str()))
        std::fprintf(stderr, "couldn't remove %s\n", root.c_str());
    if (failures) {
        std::fprintf(stderr, "%u failed\n", failures);
        return 1;
    }
    std::printf("disk cache pack test passed\n");
    return 0;
}
