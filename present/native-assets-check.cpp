// Mac check of NativeAssets against a real copy of the browser title, which never enters the repo.
// Not for CI: it needs the title's files on disk.
//
//   native-assets-check TITLES PACKED
//
// TITLES holds <title id>/content/ the way the console's 00050030 folder does. PACKED is a folder
// laid out like Biscotti Web's content (ui/layouts, browser/, mediaplayer/). It counts the archives
// and entries in each pack and compares preload.oma's with the console's own count, loads the
// title and the packed folder and compares them: every packed texture must be in the title with
// the same bytes, every packed sound must render to the same samples, and the loose files must
// match. Last, auto with no title must give the packed folder's. Exits 1 on any difference.

#include "AssetPack.h"
#include "NativeAssets.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace Present;

namespace {

// preload.oma as the console counted it on 2026-10-01.
constexpr size_t kPreloadInflated = 11475013;
constexpr size_t kPreloadArchives = 94;
constexpr size_t kPreloadEntries = 1046;

int failures;

void fail(const std::string& what)
{
    ++failures;
    printf("FAIL %s\n", what.c_str());
}

void countPack(StdioAssetFiles& files, const std::string& path, size_t& inflated, size_t& archives, size_t& entries)
{
    inflated = archives = entries = 0;
    std::vector<uint8_t> packed;
    std::vector<uint8_t> blob;
    std::vector<PackEntry> table;
    std::string why;
    if (files.read(path, 8u << 20, packed) || !inflateBounded(packed.data(), packed.size(), kMaxPackInflated, blob, why)
        || !readPackTable(blob.data(), blob.size(), table, why)) {
        fail(path + " didn't read: " + why);
        return;
    }
    inflated = blob.size();
    for (const PackEntry& entry : table) {
        std::vector<PackEntry> inside;
        if (entry.size >= 4 && !memcmp(blob.data() + entry.offset, "SARC", 4) && readSarc(blob.data() + entry.offset, entry.size, inside, why)) {
            ++archives;
            entries += inside.size();
        }
    }
    printf("%s: %zu bytes inflated, %zu files, %zu archives, %zu entries\n", path.c_str(), inflated, table.size(), archives, entries);
}

} // namespace

int main(int argc, char** argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: native-assets-check TITLES PACKED\n");
        return 2;
    }
    std::string titles = std::string(argv[1]) + "/";
    std::string packedRoot = std::string(argv[2]) + "/";
    StdioAssetFiles titleFiles(titles);
    StdioAssetFiles packedFiles(packedRoot);

    size_t inflated, archives, entries;
    countPack(titleFiles, "1001210a/content/initial.oma", inflated, archives, entries);
    countPack(titleFiles, "1001210a/content/preload.oma", inflated, archives, entries);
    if (inflated != kPreloadInflated || archives != kPreloadArchives || entries != kPreloadEntries)
        fail("preload.oma's counts differ from the console's 11475013 bytes, 94 archives, 1046 entries");

    auto print = [](const std::string& line) { printf("  %s\n", line.c_str()); };
    NativeAssetsConfig config;
    config.log = print;
    config.source = AssetSource::Title;
    printf("title:\n");
    NativeAssets fromTitle(titleFiles, packedFiles);
    fromTitle.load(config);
    printf("packed:\n");
    config.source = AssetSource::Packed;
    NativeAssets fromPacked(titleFiles, packedFiles);
    fromPacked.load(config);

    size_t same = 0;
    for (const std::string& name : fromPacked.names(AssetFamily::Texture)) {
        const Asset* title = fromTitle.open(name);
        if (!title)
            fail(name + " isn't in the title");
        else if (title->bytes != fromPacked.open(name)->bytes)
            fail(name + " differs");
        else
            ++same;
        BflimInfo info;
        if (title && !readBflim(title->bytes.data(), title->bytes.size(), info))
            fail(name + " has no BFLIM footer it reads");
    }
    printf("textures: %zu packed, %zu in the title, %zu the same\n", fromPacked.names(AssetFamily::Texture).size(),
        fromTitle.names(AssetFamily::Texture).size(), same);

    size_t sounds = 0;
    for (const std::string& name : fromPacked.names(AssetFamily::Sound)) {
        const Asset* title = fromTitle.open(name);
        const Asset* packed = fromPacked.open(name);
        if (!title || title->rate != packed->rate || title->samples != packed->samples)
            fail(name + " renders differently from the packed sound");
        else
            ++sounds;
    }
    printf("sounds: %zu packed, %zu rendered from the title, %zu the same\n", fromPacked.names(AssetFamily::Sound).size(),
        fromTitle.names(AssetFamily::Sound).size(), sounds);

    for (const char* name : { "skin", "usercss", "error", "audioonly" }) {
        const Asset* title = fromTitle.open(name);
        const Asset* packed = fromPacked.open(name);
        if (!title || !packed || title->bytes != packed->bytes)
            fail(std::string(name) + " differs between the title and the packed folder");
    }
    const Asset* favicon = fromTitle.open("favicon");
    BflimInfo info;
    if (!favicon || !readBflim(favicon->bytes.data(), favicon->bytes.size(), info))
        fail("no favicon BFLIM in the title");
    else
        printf("favicon: %ux%u, surface format 0x%02x\n", info.width, info.height, info.surfaceFormat);
    for (const std::string& name : config.miiFiles) {
        if (!fromTitle.open(name))
            fail(name + " isn't in the title");
    }

    printf("auto with no title:\n");
    StdioAssetFiles nowhere(packedRoot + "no-titles-here/");
    config.source = AssetSource::Auto;
    NativeAssets fallback(nowhere, packedFiles);
    fallback.load(config);
    if (fallback.report(AssetFamily::Texture).source != "packed" || fallback.report(AssetFamily::Skin).source != "packed")
        fail("auto didn't fall back to the packed folder");

    if (failures) {
        printf("%d failed\n", failures);
        return 1;
    }
    printf("native assets check: the title matches\n");
    return 0;
}
