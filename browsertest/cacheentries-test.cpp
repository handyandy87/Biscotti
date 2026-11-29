// Checks cacheentries.h against the disk cache's layout: 8.3 entry files in bucket folders.
//
//   cacheentries-test <scratch folder>
//
// Makes its files under the folder it is given and removes them. Exits 1 on any failure.

#include "cacheentries.h"

#include <cstdio>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace {

unsigned failures = 0;

void expect(bool ok, const std::string& name)
{
    if (ok)
        return;
    printf("FAIL %s\n", name.c_str());
    failures++;
}

void touch(const std::string& path)
{
    if (FILE* file = fopen(path.c_str(), "w"))
        fclose(file);
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 2) {
        printf("usage: cacheentries-test <scratch folder>\n");
        return 1;
    }
    std::string root = std::string(argv[1]) + "/Cache";
    mkdir(argv[1], 0777);
    mkdir(root.c_str(), 0777);
    for (const char* bucket : { "0", "A", "F", "3C" })
        mkdir((root + "/" + bucket).c_str(), 0777);

    expect(browsertest::countCacheEntries(root) == 0, "an empty folder has none");
    expect(browsertest::countCacheEntries(root + "/missing") == 0, "a folder that isn't there has none");

    touch(root + "/index.dat");
    touch(root + "/A/0A1B2C3D.0");
    touch(root + "/A/0A1B2C3D.1");
    touch(root + "/F/FFEEDDCC.0");
    touch(root + "/3C/00112233.0");
    expect(browsertest::countCacheEntries(root) == 4, "entry files in bucket folders count");

    touch(root + "/0/12345678.T");
    touch(root + "/0/index.dat.new");
    expect(browsertest::countCacheEntries(root) == 4, "a .T file and a stray file don't");

    touch(root + "/89ABCDEF.0");
    expect(browsertest::countCacheEntries(root) == 5, "the cache folder itself counts when buckets are off");

    // The old layout's two files per entry aren't entries now.
    touch(root + "/0/0123456789abcdef0123456789abcdef01234567.header");
    touch(root + "/0/0123456789abcdef0123456789abcdef01234567.content");
    expect(browsertest::countCacheEntries(root) == 5, "the old .header and .content files don't");

    expect(browsertest::isCacheEntryName("0A1B2C3D.0"), "a name");
    expect(!browsertest::isCacheEntryName("0A1B2C3.0"), "seven digits isn't one");
    expect(!browsertest::isCacheEntryName("0A1B2C3G.0"), "a non-hex digit isn't one");
    expect(!browsertest::isCacheEntryName("0A1B2C3D.T"), "a .T file isn't one");

    std::string cleanup = "rm -rf '" + std::string(argv[1]) + "'";
    if (system(cleanup.c_str()))
        printf("couldn't remove %s\n", argv[1]);

    if (failures) {
        printf("%u failed\n", failures);
        return 1;
    }
    printf("cacheentries-test: ok\n");
    return 0;
}
