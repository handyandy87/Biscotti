// The console browser's own art, sounds and files, read at run time from the browser title that's
// installed, or from a packed folder laid out like an app's content, and handed out by name. Plain
// C++, so the Mac tests run it; TitleFiles.h is the console's way into the title.
//
// load() runs once at start, off any thread that draws: it finds the title, reads and unpacks what
// the app asked for, keeps only that in memory, and lets go of the title's files before it returns,
// so no file call of the app's waits on it later. open() after that only looks in memory.
//
// Names:
//   layouts/<Layout>/timg/<Texture>.bflim   a layout texture, BFLIM bytes
//   layouts/<Layout>/blyt/<Name>.bflyt      a layout's own file, BFLYT bytes, Layout family only
//   layouts/<Layout>/anim/<Name>.bflan      one of its animations, BFLAN bytes, the same
//   sound/<EVENT>                           a UI sound, mono 16-bit samples and a rate
//   skin                                    Skin.dat's bytes, form and media control art
//   usercss                                 UserCss.dat's text, the style sheet under every page
//   error                                   error.html's text, the error page template
//   audioonly                               AudioOnly.gtx, the speaker picture for a video with no picture
//   favicon                                 the bookmark globe, BFLIM from the title or PNG packed
//   g3ds/models/<File>.bfres                a Mii body, book or animation model
//   font/<Name>.bffnt                       a bitmap font, BFFNT bytes, only the ones fontFiles names
//   message/<Pack>/surf.msbt                a language's message pack, MSBT bytes, Message family only
//
// <Layout> is the name of the layout file in the texture's archive. Archives are taken from
// initial.oma, then preload.oma, each in the order they lie in, then the two loose ones, and a
// layout whose name came up before gets "_2", "_3" and so on.
//
// With the cache on (useCache), what came from the title also comes back as one blob for the app
// to keep, and the next start takes the title's assets from it while the title's files keep their
// sizes and the app asks for the same things.
//
// A name neither source has comes back null, and the app draws without it: a flat quad, silence,
// the engine's own controls, its own error page.
//
// Provisional.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace Present {

enum class AssetSource {
    Title,
    Packed,
    // The title, and the packed folder for any kind of asset the title didn't give.
    Auto,
};

enum class AssetFamily {
    Texture,
    Sound,
    Skin,
    UserCss,
    ErrorPage,
    AudioOnly,
    Favicon,
    Mii,
    // Only the fonts config.fontFiles names, and only when families asks for it.
    Font,
    // The BFLYT and BFLAN files of config.layouts, only when families asks for it.
    Layout,
    // The message packs config.messagePacks names, only when families asks for it.
    Message,
};
constexpr int kAssetFamilies = 11;
// Every family but Font, Layout and Message, which an app asks for.
constexpr unsigned kAllAssetFamilies = (1u << static_cast<int>(AssetFamily::Font)) - 1;

constexpr unsigned assetFamilyBit(AssetFamily family)
{
    return 1u << static_cast<int>(family);
}

enum class AssetFormat {
    Bflim,
    Png,
    Gtx,
    Bfres,
    Bytes,
    Text,
    Pcm16,
    Bffnt,
};

// Statuses besides a source's own negative ones.
constexpr int kAssetTooBig = -1000;
constexpr int kAssetMissing = -1001;
constexpr int kAssetReadFailed = -1002;
constexpr int kAssetNoListing = -1003;

// One way to reach files. Paths are relative: the title source gets "<title id>/content/<file>",
// the packed source "<file>" under its folder.
class AssetFiles {
public:
    virtual ~AssetFiles() = default;
    // Gets ready to read. False with a reason when there's no way in.
    virtual bool begin(std::string& why);
    // The file's size, or a negative status.
    virtual int64_t size(const std::string& path) = 0;
    // Reads the whole file into out. 0, kAssetTooBig past cap without reading it, or a negative
    // status.
    virtual int read(const std::string& path, size_t cap, std::vector<uint8_t>& out) = 0;
    // The names in a folder, without "." and "..". 0 or a negative status.
    virtual int list(const std::string& path, std::vector<std::string>& names);
    // Lets go of what begin took. The loader calls it once it's done reading.
    virtual void end();
    // What the way in is called in the log, empty when it doesn't say.
    virtual const char* route() const;
};

// Reads with open and opendir under root, which ends in '/'. The packed source on the console
// (the wuhb's /vol/content/ or a folder on the SD card), and either source on the Mac.
class StdioAssetFiles : public AssetFiles {
public:
    explicit StdioAssetFiles(std::string root);
    int64_t size(const std::string& path) override;
    int read(const std::string& path, size_t cap, std::vector<uint8_t>& out) override;
    int list(const std::string& path, std::vector<std::string>& names) override;

private:
    std::string m_root;
};

// Tries first, and when first can't begin, second. Reads go to whichever began. The route is the
// one that began.
class FallbackFiles : public AssetFiles {
public:
    FallbackFiles(AssetFiles& first, AssetFiles& second);
    bool begin(std::string& why) override;
    int64_t size(const std::string& path) override;
    int read(const std::string& path, size_t cap, std::vector<uint8_t>& out) override;
    int list(const std::string& path, std::vector<std::string>& names) override;
    void end() override;
    const char* route() const override;

private:
    AssetFiles& m_first;
    AssetFiles& m_second;
    AssetFiles* m_active { nullptr };
};

struct BrowserTitle {
    uint32_t id;
    const char* region;
};

// The browser's title ids under 00050030, in the order they're tried.
constexpr BrowserTitle kBrowserTitles[] = {
    { 0x1001210a, "US" },
    { 0x1001220a, "EU" },
    { 0x1001200a, "JP" },
};

struct Asset {
    AssetFamily family { AssetFamily::Texture };
    AssetFormat format { AssetFormat::Bytes };
    bool fromTitle { false };
    std::vector<uint8_t> bytes;
    // A sound's rate and samples, in the host's byte order. bytes stays empty.
    uint32_t rate { 0 };
    std::vector<int16_t> samples;
};

struct NativeAssetsConfig {
    AssetSource source { AssetSource::Auto };
    // The families to read, assetFamilyBit()s. The rest aren't read from either source and aren't
    // in the log.
    unsigned families { kAllAssetFamilies };
    // Layouts whose textures, and files with the Layout family, to keep, by <Layout> as in the
    // names. Empty keeps every layout's.
    std::vector<std::string> layouts;
    // Sound events to render. Empty renders every one in the archive.
    std::vector<std::string> sounds;
    std::vector<std::string> miiFiles { "g3ds/models/MiiBodyMid.bfres", "g3ds/models/MiiAnim.bfres", "g3ds/models/ClosedBook.bfres",
        "g3ds/models/ClosedBookAnim.bfres" };
    // The bitmap fonts to keep, as the pack names them, like font/barimonoM.bffnt. None by default.
    std::vector<std::string> fontFiles;
    // The message packs to keep, by the name of their folder, like US_English. Empty keeps all 13.
    // The title has them in initial.oma, the packed folder as browser/messages/<Pack>.msbt.
    std::vector<std::string> messagePacks;
    // Gets each line without a newline. Nothing is logged without it.
    std::function<void(const std::string&)> log;
    // Microseconds from any fixed point. steady_clock without it.
    std::function<uint64_t()> clock;
};

struct AssetFamilyReport {
    // "title 1001210a", "packed" or "none".
    std::string source;
    size_t count { 0 };
    size_t bytes { 0 };
    uint64_t microseconds { 0 };
    // Why the sources that were tried gave nothing, for a family that came up empty.
    std::string why;
};

class NativeAssets {
public:
    NativeAssets(AssetFiles& title, AssetFiles& packed);

    // Before load, turns the title cache on: bytes are what freshCache() gave after an earlier
    // load, empty when there's none yet. When they were made for the same request from title files
    // of the same sizes, load takes the title's assets from them and reads no pack or sound archive.
    void useCache(std::vector<uint8_t> bytes);
    // Reads everything the config asks for, once. Never fails: what isn't found reads as not found.
    void load(const NativeAssetsConfig&);
    // After a load with the cache on that read the title itself: what it kept from the title, for
    // the app to save and hand to useCache next time. Empty when the cache held, the cache was off,
    // or the title gave an error for something asked for, so a failed read is never kept.
    const std::vector<uint8_t>& freshCache() const { return m_freshCache; }
    // Whether the last load took the title's assets from the cache.
    bool fromCache() const { return m_fromCache; }

    // The asset called name, or null when neither source had it.
    const Asset* open(const std::string& name) const;
    // Every name loaded for family, sorted.
    std::vector<std::string> names(AssetFamily) const;
    const AssetFamilyReport& report(AssetFamily family) const { return m_reports[static_cast<int>(family)]; }
    // The title used, 0 when none.
    uint32_t titleId() const { return m_title; }
    const char* region() const { return m_region; }

    static const char* familyName(AssetFamily);

private:
    void line(const char* format, ...) __attribute__((format(printf, 2, 3)));
    uint64_t now() const;
    void resolve();
    void loadFromTitle();
    void loadTitlePacks();
    void loadFromPacked(const std::vector<AssetFamily>&);
    void readPack(const std::string& file, size_t& archives, size_t& entries, std::string& why);
    // The entries in the archive, 0 when it's broken.
    size_t keepArchive(const std::string& stem, const uint8_t* data, size_t size);
    void loadTitleFile(AssetFamily, const char* name, const char* file, size_t cap, AssetFormat);
    void loadTitleSounds();
    // The title id, the sizes of every title file the loader reads and the request, as one string.
    std::string cacheKey();
    // Takes the title's assets from m_cache when its key is key. False with why, nothing kept.
    bool loadCache(const std::string& key, std::string& why);
    void makeCache(const std::string& key);
    // m_titleFiles.read, counting a failure on a file that's there.
    int readTitle(const std::string& path, size_t cap, std::vector<uint8_t>& out);
    void loadPackedLayouts(AssetFamily);
    void loadPackedSounds();
    void loadPackedFile(AssetFamily, const std::string& name, const std::string& file, size_t cap, AssetFormat);
    bool wantedLayout(AssetFamily, const std::string&) const;
    bool wantedMii(const std::string&) const;
    bool wantedFont(const std::string&) const;
    bool wantedMessage(const std::string&) const;
    bool wanted(AssetFamily family) const { return m_config.families & assetFamilyBit(family); }
    void keep(const std::string& name, AssetFamily, AssetFormat, bool fromTitle, std::vector<uint8_t> bytes);
    void noteFailure(AssetFamily, const std::string& source, const std::string& why);
    std::string titlePath(const char* file) const;

    AssetFiles& m_titleFiles;
    AssetFiles& m_packedFiles;
    NativeAssetsConfig m_config;
    std::map<std::string, Asset> m_assets;
    AssetFamilyReport m_reports[kAssetFamilies];
    uint32_t m_title { 0 };
    const char* m_region { "" };
    std::string m_titleSource;
    std::map<std::string, int> m_layoutIds;
    bool m_cacheOn { false };
    bool m_fromCache { false };
    unsigned m_titleReadErrors { 0 };
    unsigned m_titleDecodeErrors { 0 };
    std::vector<uint8_t> m_cache;
    std::vector<uint8_t> m_freshCache;
};

// The surface settings in a BFLIM's footer, as GX2 takes them. The image is at the start of the
// file.
struct BflimInfo {
    uint32_t width { 0 };
    uint32_t height { 0 };
    uint32_t surfaceFormat { 0 };
    uint32_t tileMode { 0 };
    // The three swizzle bits at bit 8, as GX2Surface holds them.
    uint32_t swizzle { 0 };
    uint32_t alignment { 0 };
    uint32_t imageSize { 0 };
    // GX2_COMP_MAP order: the source channel for red, green, blue and alpha a byte each, 0-3 for
    // the texel's channels, 4 for zero, 5 for one.
    uint32_t compMap { 0 };
};

// False when bytes isn't a BFLIM in a format the UI uses, or its image runs past the file.
bool readBflim(const uint8_t* bytes, size_t size, BflimInfo&);

} // namespace Present
