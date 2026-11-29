// cachefile.cpp on the Mac: the header, the update image, the file round trip and the sums.

#include "cachefile.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unistd.h>
#include <vector>

using namespace jsctest;

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        ++failures;
    }
}

bool near(double a, double b)
{
    return std::fabs(a - b) < 1e-6;
}

void testHash()
{
    check(hashSource("", 0) == 0x811c9dc5u, "FNV-1a of nothing");
    check(hashSource("a", 1) == 0xe40c292cu, "FNV-1a of a");
    check(hashSource("foobar", 6) == 0xbf9cf968u, "FNV-1a of foobar");
}

void testHeader()
{
    CacheHeader header;
    header.sourceBytes = 948850;
    header.sourceHash = 0xdeadbeef;
    header.payloadBytes = 0x01020304;
    header.coldMicros = 162000;
    header.encodeMicros = 41234;
    uint8_t bytes[kCacheHeaderSize];
    writeHeader(header, bytes);
    const uint8_t start[] = { 'J', 'S', 'C', 'B', 0, 0, 0, 1 };
    check(!memcmp(bytes, start, sizeof(start)), "header starts with the magic and format, big-endian");
    const uint8_t payload[] = { 1, 2, 3, 4 };
    check(!memcmp(bytes + 16, payload, sizeof(payload)), "payload size is big-endian at 16");
    check(!bytes[28] && !bytes[31], "the last word is zero");

    CacheHeader back;
    check(readHeader(bytes, sizeof(bytes), back) == CacheRead::Ok, "header reads back");
    check(back.sourceBytes == 948850 && back.sourceHash == 0xdeadbeef && back.payloadBytes == 0x01020304
            && back.coldMicros == 162000 && back.encodeMicros == 41234,
        "every field round trips");

    check(readHeader(bytes, kCacheHeaderSize - 1, back) == CacheRead::Short, "31 bytes is short");
    bytes[0] = 'X';
    check(readHeader(bytes, sizeof(bytes), back) == CacheRead::BadMagic, "wrong magic");
    bytes[0] = 'J';
    bytes[7] = 2;
    check(readHeader(bytes, sizeof(bytes), back) == CacheRead::OtherFormat, "another format");
}

void testNames()
{
    check(cacheFileName("commons.fb63.js") == "commons.fb63.js.jsbc", "plain name kept");
    check(cacheFileName("pages/_app-1 2.js") == "pages__app-1_2.js.jsbc", "slash and space become _");
}

// The order CachedBytecode::commitUpdates gives a fresh cache: the global update at 0, then per
// function a pointer patch and a metadata patch inside what's already there, and its code block
// after everything before it.
void testUpdateImage()
{
    std::vector<uint8_t> global(64, 0xaa);
    std::vector<uint8_t> function(16, 0xbb);
    UpdateImage image(global.size() + function.size());
    check(!image.complete(), "empty image isn't complete");
    check(image.place(0, global.data(), global.size()), "global update placed");
    check(!image.complete(), "global alone doesn't reach the end");
    const uint8_t pointer[] = { 0, 0, 0, 0x20 };
    check(image.place(12, pointer, sizeof(pointer)), "pointer patch inside the global");
    const uint8_t metadata[] = { 7, 7 };
    check(image.place(40, metadata, sizeof(metadata)), "metadata patch inside the global");
    check(image.place(64, function.data(), function.size()), "function code block appended");
    check(image.complete(), "image complete");
    const auto& bytes = image.bytes();
    check(bytes[11] == 0xaa && bytes[12] == 0 && bytes[15] == 0x20 && bytes[16] == 0xaa, "pointer patch landed over the global");
    check(bytes[40] == 7 && bytes[41] == 7 && bytes[42] == 0xaa, "metadata patch landed");
    check(bytes[63] == 0xaa && bytes[64] == 0xbb && bytes[79] == 0xbb, "function after the global");

    UpdateImage past(8);
    const uint8_t four[4] = { };
    check(past.place(4, four, 4), "up to the end is fine");
    check(!past.place(5, four, 4), "past the end refused");
    check(!past.complete(), "a refused update spoils the image");
    UpdateImage negative(8);
    check(!negative.place(-1, four, 1), "negative offset refused");
    UpdateImage huge(8);
    check(!huge.place(9, four, 0), "offset past the end refused even when empty");
}

std::string tempDir()
{
    const char* base = getenv("TMPDIR");
    std::string path = std::string(base && *base ? base : "/tmp") + "/jsctest-cachefile-XXXXXX";
    const char* made = mkdtemp(path.data());
    return made ? made : "";
}

void testFiles()
{
    std::string dir = tempDir();
    check(!dir.empty(), "temp dir");
    std::string path = dir + "/" + cacheFileName("a.js");
    const char source[] = "var a = 1;";
    uint32_t hash = hashSource(source, sizeof(source) - 1);

    std::vector<uint8_t> payload(1000);
    for (size_t i = 0; i < payload.size(); ++i)
        payload[i] = i * 7;
    CacheHeader header;
    header.sourceBytes = sizeof(source) - 1;
    header.sourceHash = hash;
    header.payloadBytes = 1; // writeCacheFile sets it from the size
    header.coldMicros = toMicros(12.3456);
    header.encodeMicros = toMicros(2.5);
    check(writeCacheFile(path, header, payload.data(), payload.size()), "file written");

    std::vector<uint8_t> buffer;
    auto allocate = [&](size_t size) -> uint8_t* {
        buffer.assign(size, 0);
        return buffer.data();
    };
    CacheHeader read;
    check(readCacheFile(path, sizeof(source) - 1, hash, read, allocate) == CacheRead::Ok, "file reads back");
    check(read.payloadBytes == 1000 && buffer == payload, "payload round trips");
    check(near(toMs(read.coldMicros), 12.346) && near(toMs(read.encodeMicros), 2.5), "times kept to the microsecond");

    buffer.clear();
    check(readCacheFile(path, sizeof(source) - 1, hash + 1, read, allocate) == CacheRead::Stale, "other hash is stale");
    check(readCacheFile(path, sizeof(source), hash, read, allocate) == CacheRead::Stale, "other length is stale");
    check(buffer.empty(), "a stale file allocates nothing");
    check(readCacheFile(path, sizeof(source) - 1, hash, read, [](size_t) -> uint8_t* { return nullptr; }) == CacheRead::NoMemory, "no memory");
    check(readCacheFile(dir + "/none.jsbc", 1, 1, read, allocate) == CacheRead::Missing, "missing file");

    check(!truncate(path.c_str(), kCacheHeaderSize + 999), "truncate");
    check(readCacheFile(path, sizeof(source) - 1, hash, read, allocate) == CacheRead::Short, "payload cut short");
    check(!truncate(path.c_str(), 10), "truncate");
    check(readCacheFile(path, sizeof(source) - 1, hash, read, allocate) == CacheRead::Short, "header cut short");

    check(writeCacheFile(path, header, nullptr, 0), "empty payload written");
    check(readCacheFile(path, sizeof(source) - 1, hash, read, allocate) == CacheRead::Short, "empty payload reads as short");

    check(!writeCacheFile(dir + "/no/such/dir.jsbc", header, payload.data(), payload.size()), "unwritable path fails");

    unlink(path.c_str());
    rmdir(dir.c_str());
}

void testTotals()
{
    check(toMicros(-1) == 0 && toMicros(0.0004) == 0 && toMicros(0.0006) == 1, "micros round and clamp");

    CacheHit hit { 162.0, 10.5, 60.0, 2000000 };
    check(near(hit.netMs(), 91.5), "net saving of one script");
    CacheHit loss { 5.0, 3.0, 4.0, 10000 };
    check(near(loss.netMs(), -2.0), "a script that costs more than it saves");

    CacheTotals totals;
    totals.add(hit);
    totals.add(loss);
    totals.add(CacheWrite { 20.0, 4.0, 6.0, 30000 });
    check(totals.hits == 2 && totals.writes == 1, "counts");
    check(near(totals.hitColdMs, 167.0) && near(totals.readMs, 13.5) && near(totals.warmMs, 64.0), "hit sums");
    check(totals.hitBytes == 2010000 && totals.writeBytes == 30000, "byte sums");
    check(near(totals.netMs(), 89.5), "net saving in total");
    check(near(totals.writeColdMs, 20.0) && near(totals.encodeMs, 4.0) && near(totals.writeMs, 6.0), "write sums");
}

} // namespace

int main()
{
    testHash();
    testHeader();
    testNames();
    testUpdateImage();
    testFiles();
    testTotals();
    if (failures) {
        printf("%d failed\n", failures);
        return 1;
    }
    printf("cachefile: all passed\n");
    return 0;
}
