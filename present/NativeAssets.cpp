#include "NativeAssets.h"

#include "AssetPack.h"
#include "CardFile.h"
#include "SoundArchive.h"

#include <dirent.h>

#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace Present {

namespace {

// Caps on what one file may be. Each is several times the browser's own.
constexpr size_t kMaxPackRead = 8u << 20;
constexpr size_t kMaxLooseArc = 1u << 20;
constexpr size_t kMaxLooseArcInflated = 8u << 20;
constexpr size_t kMaxTexture = 4u << 20;
constexpr size_t kMaxSkin = 2u << 20;
constexpr size_t kMaxText = 64u << 10;
constexpr size_t kMaxPicture = 2u << 20;
constexpr size_t kMaxModel = 4u << 20;
constexpr size_t kMaxFont = 512u << 10;
constexpr size_t kMaxMessage = 256u << 10;
constexpr size_t kMaxSoundPack = 16u << 20;
constexpr size_t kMaxListed = 4096;

const char* const kPacks[] = { "initial.oma", "preload.oma" };
const char* const kLooseArcs[] = { "layouts/bodies/HomeNixSign.arc", "layouts/parts/CanvasMpInline.arc" };
// The 13 packs the title has, which the packed folder is read for when config names none.
const char* const kMessagePacks[] = { "EU_Dutch", "EU_English", "EU_French", "EU_German", "EU_Italian", "EU_Portuguese", "EU_Russian",
    "EU_Spanish", "JP_Japanese", "US_English", "US_French", "US_Portuguese", "US_Spanish" };
const char* const kFaviconTexture = "layouts/BmStartPage/timg/DummyFavicon^o.bflim";
const char* const kSoundArchive = "sound/wiiu_surf.bfsar";
// The single files the title source reads, whose sizes go in the cache's key with the packs'.
const char* const kTitleFiles[] = { "browser/Skin.dat", "browser/UserCss.dat", "browser/error.html", "mediaplayer/AudioOnly.gtx" };

// The title cache: "NAC1", 0x01020304 in the host's order, the key's length and the key, the count,
// then each asset (the name's length as 16 bits and the name, family, format, two bytes of 0, rate,
// the byte count, the sample count, the bytes, the samples), then "END1" and the count again.
const char kCacheMagic[4] = { 'N', 'A', 'C', '1' };
const char kCacheEnd[4] = { 'E', 'N', 'D', '1' };
constexpr uint32_t kCacheOrder = 0x01020304;
constexpr size_t kMaxCacheName = 1024;

void putRaw(std::vector<uint8_t>& out, const void* data, size_t size)
{
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    out.insert(out.end(), bytes, bytes + size);
}

void put32(std::vector<uint8_t>& out, uint32_t value)
{
    putRaw(out, &value, 4);
}

// Reads the cache front to back, false past its end.
struct CacheReader {
    const std::vector<uint8_t>& bytes;
    size_t at { 0 };

    bool raw(void* out, size_t size)
    {
        if (!size)
            return true;
        if (size > bytes.size() - at)
            return false;
        memcpy(out, bytes.data() + at, size);
        at += size;
        return true;
    }
    bool u32(uint32_t& out) { return raw(&out, 4); }
    bool text(std::string& out, size_t size)
    {
        if (size > bytes.size() - at)
            return false;
        out.assign(reinterpret_cast<const char*>(bytes.data()) + at, size);
        at += size;
        return true;
    }
};

const char* const kFamilyNames[kAssetFamilies] = { "textures", "sounds", "skin", "user css", "error page", "audio only picture",
    "favicon", "Mii models", "fonts", "layouts", "message packs" };

bool endsWith(const std::string& text, const char* tail)
{
    size_t length = strlen(tail);
    return text.size() >= length && text.compare(text.size() - length, length, tail) == 0;
}

bool startsWith(const std::string& text, const char* head)
{
    return text.compare(0, strlen(head), head) == 0;
}

uint32_t be32(const uint8_t* p)
{
    return static_cast<uint32_t>(p[0]) << 24 | static_cast<uint32_t>(p[1]) << 16 | static_cast<uint32_t>(p[2]) << 8 | p[3];
}

uint16_t be16(const uint8_t* p)
{
    return static_cast<uint16_t>(p[0] << 8 | p[1]);
}

std::string status(int code)
{
    switch (code) {
    case kAssetTooBig:
        return "too big";
    case kAssetMissing:
        return "missing";
    case kAssetReadFailed:
        return "read failed";
    case kAssetNoListing:
        return "can't list";
    default:
        return std::to_string(code);
    }
}

} // namespace

bool AssetFiles::begin(std::string&)
{
    return true;
}

int AssetFiles::list(const std::string&, std::vector<std::string>&)
{
    return kAssetNoListing;
}

void AssetFiles::end()
{
}

const char* AssetFiles::route() const
{
    return "";
}

FallbackFiles::FallbackFiles(AssetFiles& first, AssetFiles& second)
    : m_first(first)
    , m_second(second)
{
}

bool FallbackFiles::begin(std::string& why)
{
    end();
    std::string firstWhy;
    if (m_first.begin(firstWhy)) {
        m_active = &m_first;
        return true;
    }
    std::string secondWhy;
    if (m_second.begin(secondWhy)) {
        m_active = &m_second;
        return true;
    }
    why = firstWhy + "; " + secondWhy;
    return false;
}

int64_t FallbackFiles::size(const std::string& path)
{
    return m_active ? m_active->size(path) : kAssetReadFailed;
}

int FallbackFiles::read(const std::string& path, size_t cap, std::vector<uint8_t>& out)
{
    out.clear();
    return m_active ? m_active->read(path, cap, out) : kAssetReadFailed;
}

int FallbackFiles::list(const std::string& path, std::vector<std::string>& names)
{
    names.clear();
    return m_active ? m_active->list(path, names) : kAssetNoListing;
}

void FallbackFiles::end()
{
    if (m_active)
        m_active->end();
    m_active = nullptr;
}

const char* FallbackFiles::route() const
{
    return m_active ? m_active->route() : "";
}

StdioAssetFiles::StdioAssetFiles(std::string root)
    : m_root(std::move(root))
{
}

// stat, so asking for a size opens nothing. A folder counts as missing.
int64_t StdioAssetFiles::size(const std::string& path)
{
    struct stat info { };
    if (::stat((m_root + path).c_str(), &info) != 0 || !S_ISREG(info.st_mode))
        return kAssetMissing;
    return info.st_size;
}

// readFile reads the whole file in one call.
int StdioAssetFiles::read(const std::string& path, size_t cap, std::vector<uint8_t>& out)
{
    if (Present::readFile(m_root + path, out, cap))
        return 0;
    if (errno == EFBIG)
        return kAssetTooBig;
    return errno == EIO ? kAssetReadFailed : kAssetMissing;
}

int StdioAssetFiles::list(const std::string& path, std::vector<std::string>& names)
{
    names.clear();
    DIR* folder = opendir((m_root + path).c_str());
    if (!folder)
        return kAssetMissing;
    while (dirent* entry = readdir(folder)) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
            continue;
        if (names.size() == kMaxListed)
            break;
        names.push_back(entry->d_name);
    }
    closedir(folder);
    std::sort(names.begin(), names.end());
    return 0;
}

NativeAssets::NativeAssets(AssetFiles& title, AssetFiles& packed)
    : m_titleFiles(title)
    , m_packedFiles(packed)
{
}

const char* NativeAssets::familyName(AssetFamily family)
{
    return kFamilyNames[static_cast<int>(family)];
}

void NativeAssets::line(const char* format, ...)
{
    if (!m_config.log)
        return;
    char text[512];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    m_config.log(std::string("assets: ") + text);
}

uint64_t NativeAssets::now() const
{
    if (m_config.clock)
        return m_config.clock();
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::string NativeAssets::titlePath(const char* file) const
{
    char id[16];
    snprintf(id, sizeof(id), "%08x", static_cast<unsigned>(m_title));
    return std::string(id) + "/content/" + file;
}

bool NativeAssets::wantedLayout(AssetFamily family, const std::string& layout) const
{
    return wanted(family)
        && (m_config.layouts.empty() || std::find(m_config.layouts.begin(), m_config.layouts.end(), layout) != m_config.layouts.end());
}

bool NativeAssets::wantedMii(const std::string& file) const
{
    return wanted(AssetFamily::Mii) && std::find(m_config.miiFiles.begin(), m_config.miiFiles.end(), file) != m_config.miiFiles.end();
}

bool NativeAssets::wantedFont(const std::string& file) const
{
    return wanted(AssetFamily::Font) && std::find(m_config.fontFiles.begin(), m_config.fontFiles.end(), file) != m_config.fontFiles.end();
}

// file is a pack's name for it, message/<Pack>/surf.msbt.
bool NativeAssets::wantedMessage(const std::string& file) const
{
    if (!wanted(AssetFamily::Message) || !startsWith(file, "message/") || !endsWith(file, "/surf.msbt"))
        return false;
    std::string pack = file.substr(8, file.size() - 8 - 10);
    return pack.find('/') == std::string::npos
        && (m_config.messagePacks.empty() || std::find(m_config.messagePacks.begin(), m_config.messagePacks.end(), pack) != m_config.messagePacks.end());
}

void NativeAssets::keep(const std::string& name, AssetFamily family, AssetFormat format, bool fromTitle, std::vector<uint8_t> bytes)
{
    AssetFamilyReport& report = m_reports[static_cast<int>(family)];
    if (m_assets.count(name))
        return;
    report.count += 1;
    report.bytes += bytes.size();
    Asset& asset = m_assets[name];
    asset.family = family;
    asset.format = format;
    asset.fromTitle = fromTitle;
    asset.bytes = std::move(bytes);
}

void NativeAssets::noteFailure(AssetFamily family, const std::string& source, const std::string& why)
{
    std::string& text = m_reports[static_cast<int>(family)].why;
    if (!text.empty())
        text += "; ";
    text += source + ": " + why;
}

void NativeAssets::load(const NativeAssetsConfig& config)
{
    m_config = config;
    m_assets.clear();
    for (AssetFamilyReport& report : m_reports)
        report = AssetFamilyReport();
    m_title = 0;
    m_region = "";
    m_layoutIds.clear();
    m_fromCache = false;
    m_freshCache.clear();
    m_titleReadErrors = 0;
    m_titleDecodeErrors = 0;
    uint64_t started = now();

    if (m_config.source != AssetSource::Packed) {
        std::string why;
        if (!m_titleFiles.begin(why)) {
            line("title source off: %s", why.c_str());
            for (int family = 0; family < kAssetFamilies; ++family) {
                if (wanted(static_cast<AssetFamily>(family)))
                    noteFailure(static_cast<AssetFamily>(family), "title", why);
            }
        } else {
            resolve();
            std::string key;
            if (m_title && m_cacheOn) {
                key = cacheKey();
                if (!m_cache.empty()) {
                    uint64_t cacheStarted = now();
                    std::string why;
                    m_fromCache = loadCache(key, why);
                    if (m_fromCache)
                        line("cache: %u assets from the last read of the title, %u bytes, %u ms", static_cast<unsigned>(m_assets.size()),
                            static_cast<unsigned>(m_cache.size()), static_cast<unsigned>((now() - cacheStarted) / 1000));
                    else
                        line("cache: not used, %s", why.c_str());
                } else
                    line("cache: none yet, so the title's files");
            }
            m_cache = std::vector<uint8_t>();
            if (m_title && !m_fromCache)
                loadFromTitle();
            m_titleFiles.end();
            line("title files closed after %u ms", static_cast<unsigned>((now() - started) / 1000));
            if (m_title && m_cacheOn && !m_fromCache)
                makeCache(key);
        }
    }
    m_cacheOn = false;

    std::vector<AssetFamily> rest;
    for (int family = 0; family < kAssetFamilies; ++family) {
        if (!wanted(static_cast<AssetFamily>(family)))
            continue;
        if (m_config.source == AssetSource::Packed || (m_config.source == AssetSource::Auto && !m_reports[family].count))
            rest.push_back(static_cast<AssetFamily>(family));
    }
    if (!rest.empty()) {
        std::string why;
        if (!m_packedFiles.begin(why)) {
            for (AssetFamily family : rest)
                noteFailure(family, "packed", why);
        } else {
            loadFromPacked(rest);
            m_packedFiles.end();
        }
    }

    for (int family = 0; family < kAssetFamilies; ++family) {
        AssetFamilyReport& report = m_reports[family];
        if (!wanted(static_cast<AssetFamily>(family)))
            continue;
        if (!report.count) {
            report.source = "none";
            line("%s not found (%s)", kFamilyNames[family], report.why.empty() ? "no source asked" : report.why.c_str());
            continue;
        }
        line("%s from %s, %u, %u bytes, %u ms", kFamilyNames[family], report.source.c_str(), static_cast<unsigned>(report.count),
            static_cast<unsigned>(report.bytes), static_cast<unsigned>(report.microseconds / 1000));
    }
    line("loaded %u assets in %u ms", static_cast<unsigned>(m_assets.size()), static_cast<unsigned>((now() - started) / 1000));
}

int NativeAssets::readTitle(const std::string& path, size_t cap, std::vector<uint8_t>& out)
{
    int got = m_titleFiles.read(path, cap, out);
    if (got && m_titleFiles.size(path) >= 0)
        ++m_titleReadErrors;
    return got;
}

void NativeAssets::useCache(std::vector<uint8_t> bytes)
{
    m_cacheOn = true;
    m_cache = std::move(bytes);
}

std::string NativeAssets::cacheKey()
{
    char text[64];
    snprintf(text, sizeof(text), "title %08x, families %x, sizes", static_cast<unsigned>(m_title), m_config.families);
    std::string key = text;
    auto size = [&](const char* file) {
        snprintf(text, sizeof(text), " %lld", static_cast<long long>(m_titleFiles.size(titlePath(file))));
        key += std::string(" ") + file + text;
    };
    for (const char* file : kPacks)
        size(file);
    for (const char* file : kLooseArcs)
        size(file);
    size(kSoundArchive);
    for (const char* file : kTitleFiles)
        size(file);
    auto list = [&](const char* name, const std::vector<std::string>& names) {
        key += std::string(", ") + name;
        for (const std::string& each : names)
            key += " " + each;
    };
    list("layouts", m_config.layouts);
    list("sounds", m_config.sounds);
    list("mii", m_config.miiFiles);
    list("fonts", m_config.fontFiles);
    list("message packs", m_config.messagePacks);
    return key;
}

bool NativeAssets::loadCache(const std::string& key, std::string& why)
{
    CacheReader reader { m_cache };
    char magic[4];
    uint32_t order = 0, keySize = 0, count = 0;
    std::string stored;
    if (!reader.raw(magic, 4) || memcmp(magic, kCacheMagic, 4) || !reader.u32(order) || order != kCacheOrder) {
        why = "not a cache this build reads";
        return false;
    }
    if (!reader.u32(keySize) || !reader.text(stored, keySize) || !reader.u32(count)) {
        why = "cut short";
        return false;
    }
    if (stored != key) {
        why = "the title's files or the request changed";
        return false;
    }
    std::map<std::string, Asset> assets;
    for (uint32_t index = 0; index < count; ++index) {
        uint16_t nameSize = 0;
        uint8_t kinds[4];
        uint32_t rate = 0, byteCount = 0, sampleCount = 0;
        std::string name;
        if (!reader.raw(&nameSize, 2) || nameSize > kMaxCacheName || !reader.text(name, nameSize) || !reader.raw(kinds, 4) || !reader.u32(rate)
            || !reader.u32(byteCount) || !reader.u32(sampleCount) || byteCount > m_cache.size() - reader.at
            || sampleCount > (m_cache.size() - reader.at - byteCount) / 2 || kinds[0] >= kAssetFamilies
            || kinds[1] > static_cast<uint8_t>(AssetFormat::Bffnt)) {
            why = "cut short";
            return false;
        }
        Asset& asset = assets[name];
        asset.family = static_cast<AssetFamily>(kinds[0]);
        asset.format = static_cast<AssetFormat>(kinds[1]);
        asset.fromTitle = true;
        asset.rate = rate;
        asset.bytes.resize(byteCount);
        asset.samples.resize(sampleCount);
        reader.raw(asset.bytes.data(), byteCount);
        reader.raw(asset.samples.data(), sampleCount * 2);
    }
    uint32_t endCount = 0;
    if (!reader.raw(magic, 4) || memcmp(magic, kCacheEnd, 4) || !reader.u32(endCount) || endCount != count || reader.at != m_cache.size()) {
        why = "cut short";
        return false;
    }
    m_assets = std::move(assets);
    for (const auto& [name, asset] : m_assets) {
        AssetFamilyReport& report = m_reports[static_cast<int>(asset.family)];
        report.count += 1;
        report.bytes += asset.family == AssetFamily::Sound ? asset.samples.size() * 2 : asset.bytes.size();
        report.source = m_titleSource;
    }
    return true;
}

void NativeAssets::makeCache(const std::string& key)
{
    // A file that's there and didn't read would stay missing for as long as the cache holds. A file
    // that isn't there is in the key.
    if (m_titleReadErrors) {
        line("cache: not written, %u of the title's files didn't read", m_titleReadErrors);
        return;
    }
    // A file that read and didn't decode keeps its size when it's put right, so the key can't tell.
    if (m_titleDecodeErrors) {
        line("cache: not written, %u of the title's files didn't decode", m_titleDecodeErrors);
        return;
    }
    if (m_assets.empty())
        return;
    std::vector<uint8_t> out;
    size_t total = 64 + key.size();
    for (const auto& [name, asset] : m_assets)
        total += 20 + name.size() + asset.bytes.size() + asset.samples.size() * 2;
    out.reserve(total);
    putRaw(out, kCacheMagic, 4);
    put32(out, kCacheOrder);
    put32(out, static_cast<uint32_t>(key.size()));
    putRaw(out, key.data(), key.size());
    put32(out, static_cast<uint32_t>(m_assets.size()));
    for (const auto& [name, asset] : m_assets) {
        uint16_t nameSize = static_cast<uint16_t>(name.size());
        uint8_t kinds[4] = { static_cast<uint8_t>(asset.family), static_cast<uint8_t>(asset.format), 0, 0 };
        putRaw(out, &nameSize, 2);
        putRaw(out, name.data(), name.size());
        putRaw(out, kinds, 4);
        put32(out, asset.rate);
        put32(out, static_cast<uint32_t>(asset.bytes.size()));
        put32(out, static_cast<uint32_t>(asset.samples.size()));
        putRaw(out, asset.bytes.data(), asset.bytes.size());
        putRaw(out, asset.samples.data(), asset.samples.size() * 2);
    }
    putRaw(out, kCacheEnd, 4);
    put32(out, static_cast<uint32_t>(m_assets.size()));
    m_freshCache = std::move(out);
    line("cache: %u assets, %u bytes, for the app to keep", static_cast<unsigned>(m_assets.size()), static_cast<unsigned>(m_freshCache.size()));
}

void NativeAssets::resolve()
{
    std::string tried;
    for (const BrowserTitle& title : kBrowserTitles) {
        char path[48];
        snprintf(path, sizeof(path), "%08x/content/preload.oma", static_cast<unsigned>(title.id));
        int64_t size = m_titleFiles.size(path);
        if (size > 0) {
            m_title = title.id;
            m_region = title.region;
            break;
        }
        if (!tried.empty())
            tried += ", ";
        tried += std::string(title.region) + " " + (size == 0 ? std::string("empty") : status(static_cast<int>(size)));
    }
    if (!m_title) {
        line("no browser title (%s), so the plain look unless the packed folder has it", tried.c_str());
        for (int family = 0; family < kAssetFamilies; ++family)
            noteFailure(static_cast<AssetFamily>(family), "title", "no browser title");
        return;
    }
    char id[16];
    snprintf(id, sizeof(id), "%08x", static_cast<unsigned>(m_title));
    m_titleSource = std::string("title ") + id;
    std::string route = m_titleFiles.route();
    if (!route.empty())
        route = " through " + route + " files";
    line("title %s (%s)%s%s%s", id, m_region, route.c_str(), tried.empty() ? "" : ", before it ", tried.c_str());
}

size_t NativeAssets::keepArchive(const std::string& stem, const uint8_t* data, size_t size)
{
    std::vector<PackEntry> entries;
    std::string why;
    if (!readSarc(data, size, entries, why)) {
        ++m_titleDecodeErrors;
        noteFailure(AssetFamily::Texture, m_titleSource, stem + " " + why);
        if (wanted(AssetFamily::Layout))
            noteFailure(AssetFamily::Layout, m_titleSource, stem + " " + why);
        return 0;
    }
    // The layout's name is its .bflyt's, and a second archive with the same one gets "_2".
    std::string id = stem;
    for (const PackEntry& entry : entries) {
        if (endsWith(entry.name, ".bflyt")) {
            size_t slash = entry.name.rfind('/');
            id = entry.name.substr(slash + 1, entry.name.size() - slash - 1 - 6);
            break;
        }
    }
    int seen = ++m_layoutIds[id];
    if (seen > 1)
        id += "_" + std::to_string(seen);
    bool layout = wantedLayout(AssetFamily::Texture, id);
    bool files = wantedLayout(AssetFamily::Layout, id);
    for (const PackEntry& entry : entries) {
        if (files && ((startsWith(entry.name, "blyt/") && endsWith(entry.name, ".bflyt")) || (startsWith(entry.name, "anim/") && endsWith(entry.name, ".bflan")))) {
            std::string name = "layouts/" + id + "/" + entry.name;
            if (entry.size > kMaxTexture)
                noteFailure(AssetFamily::Layout, m_titleSource, name + " too big");
            else
                keep(name, AssetFamily::Layout, AssetFormat::Bytes, true, std::vector<uint8_t>(data + entry.offset, data + entry.offset + entry.size));
            continue;
        }
        if (!startsWith(entry.name, "timg/") || !endsWith(entry.name, ".bflim"))
            continue;
        std::string name = "layouts/" + id + "/" + entry.name;
        bool favicon = name == kFaviconTexture && wanted(AssetFamily::Favicon);
        if (!layout && !favicon)
            continue;
        if (entry.size > kMaxTexture) {
            noteFailure(AssetFamily::Texture, m_titleSource, name + " too big");
            continue;
        }
        std::vector<uint8_t> bytes(data + entry.offset, data + entry.offset + entry.size);
        if (favicon)
            keep("favicon", AssetFamily::Favicon, AssetFormat::Bflim, true, bytes);
        if (layout)
            keep(name, AssetFamily::Texture, AssetFormat::Bflim, true, std::move(bytes));
    }
    return entries.size();
}

void NativeAssets::readPack(const std::string& file, size_t& allArchives, size_t& allEntries, std::string& why)
{
    size_t archives = 0;
    size_t entries = 0;
    std::vector<uint8_t> packed;
    int got = readTitle(titlePath(file.c_str()), kMaxPackRead, packed);
    if (got) {
        why = file + " " + status(got);
        return;
    }
    std::vector<uint8_t> blob;
    bool inflated = inflateBounded(packed.data(), packed.size(), kMaxPackInflated, blob, why);
    packed = std::vector<uint8_t>();
    if (!inflated) {
        ++m_titleDecodeErrors;
        why = file + " " + why;
        return;
    }
    std::vector<PackEntry> table;
    if (!readPackTable(blob.data(), blob.size(), table, why)) {
        ++m_titleDecodeErrors;
        why = file + " " + why;
        return;
    }
    // Archives are taken in the order they lie in, which numbers the layouts.
    std::stable_sort(table.begin(), table.end(), [](const PackEntry& a, const PackEntry& b) { return a.offset < b.offset; });
    for (const PackEntry& entry : table) {
        const uint8_t* data = blob.data() + entry.offset;
        if (endsWith(entry.name, ".arc") && entry.size >= 0x20 && !memcmp(data, "SARC", 4)) {
            size_t slash = entry.name.rfind('/');
            std::string stem = entry.name.substr(slash + 1, entry.name.size() - slash - 5);
            size_t inside = keepArchive(stem, data, entry.size);
            archives += inside != 0;
            entries += inside;
        } else if (wantedMii(entry.name)) {
            if (entry.size > kMaxModel)
                noteFailure(AssetFamily::Mii, m_titleSource, entry.name + " too big");
            else
                keep(entry.name, AssetFamily::Mii, AssetFormat::Bfres, true, std::vector<uint8_t>(data, data + entry.size));
        } else if (wantedFont(entry.name)) {
            if (entry.size > kMaxFont)
                noteFailure(AssetFamily::Font, m_titleSource, entry.name + " too big");
            else
                keep(entry.name, AssetFamily::Font, AssetFormat::Bffnt, true, std::vector<uint8_t>(data, data + entry.size));
        } else if (wantedMessage(entry.name)) {
            if (entry.size > kMaxMessage)
                noteFailure(AssetFamily::Message, m_titleSource, entry.name + " too big");
            else
                keep(entry.name, AssetFamily::Message, AssetFormat::Bytes, true, std::vector<uint8_t>(data, data + entry.size));
        }
    }
    line("%s %s: %u bytes inflated, %u files, %u archives, %u entries", m_titleSource.c_str(), file.c_str(),
        static_cast<unsigned>(blob.size()), static_cast<unsigned>(table.size()), static_cast<unsigned>(archives),
        static_cast<unsigned>(entries));
    allArchives += archives;
    allEntries += entries;
}

void NativeAssets::loadTitleFile(AssetFamily family, const char* name, const char* file, size_t cap, AssetFormat format)
{
    uint64_t started = now();
    std::vector<uint8_t> bytes;
    int got = readTitle(titlePath(file), cap, bytes);
    if (got) {
        noteFailure(family, m_titleSource, std::string(file) + " " + status(got));
        return;
    }
    keep(name, family, format, true, std::move(bytes));
    m_reports[static_cast<int>(family)].microseconds += now() - started;
}

void NativeAssets::loadTitleSounds()
{
    uint64_t started = now();
    std::vector<uint8_t> archive;
    int got = readTitle(titlePath(kSoundArchive), kMaxSoundArchive, archive);
    if (got) {
        noteFailure(AssetFamily::Sound, m_titleSource, std::string(kSoundArchive) + " " + status(got));
        return;
    }
    std::vector<std::string> names = m_config.sounds;
    std::string why;
    if (names.empty() && !soundNames(archive.data(), archive.size(), names, why)) {
        ++m_titleDecodeErrors;
        noteFailure(AssetFamily::Sound, m_titleSource, why);
        return;
    }
    std::vector<RenderedSound> sounds;
    std::vector<std::string> skipped;
    if (!renderSounds(archive.data(), archive.size(), names, sounds, skipped, why)) {
        ++m_titleDecodeErrors;
        noteFailure(AssetFamily::Sound, m_titleSource, why);
        return;
    }
    AssetFamilyReport& report = m_reports[static_cast<int>(AssetFamily::Sound)];
    for (RenderedSound& sound : sounds) {
        std::string name = "sound/" + sound.name;
        if (m_assets.count(name))
            continue;
        Asset& asset = m_assets[name];
        asset.family = AssetFamily::Sound;
        asset.format = AssetFormat::Pcm16;
        asset.fromTitle = true;
        asset.rate = sound.rate;
        asset.samples = std::move(sound.samples);
        report.count += 1;
        report.bytes += asset.samples.size() * 2;
    }
    if (!skipped.empty()) {
        std::string list;
        for (size_t i = 0; i < skipped.size() && i < 4; ++i)
            list += (i ? ", " : "") + skipped[i];
        line("%s sounds skipped: %u (%s%s)", m_titleSource.c_str(), static_cast<unsigned>(skipped.size()), list.c_str(),
            skipped.size() > 4 ? ", ..." : "");
    }
    report.microseconds += now() - started;
}

void NativeAssets::loadFromTitle()
{
    if (wanted(AssetFamily::Texture) || wanted(AssetFamily::Favicon) || wanted(AssetFamily::Mii) || wanted(AssetFamily::Font) || wanted(AssetFamily::Layout)
        || wanted(AssetFamily::Message))
        loadTitlePacks();
    if (wanted(AssetFamily::Sound))
        loadTitleSounds();
    if (wanted(AssetFamily::Skin))
        loadTitleFile(AssetFamily::Skin, "skin", "browser/Skin.dat", kMaxSkin, AssetFormat::Bytes);
    if (wanted(AssetFamily::UserCss))
        loadTitleFile(AssetFamily::UserCss, "usercss", "browser/UserCss.dat", kMaxText, AssetFormat::Text);
    if (wanted(AssetFamily::ErrorPage))
        loadTitleFile(AssetFamily::ErrorPage, "error", "browser/error.html", kMaxText, AssetFormat::Text);
    if (wanted(AssetFamily::AudioOnly))
        loadTitleFile(AssetFamily::AudioOnly, "audioonly", "mediaplayer/AudioOnly.gtx", kMaxPicture, AssetFormat::Gtx);
    for (AssetFamily family : { AssetFamily::Sound, AssetFamily::Skin, AssetFamily::UserCss, AssetFamily::ErrorPage, AssetFamily::AudioOnly }) {
        AssetFamilyReport& report = m_reports[static_cast<int>(family)];
        if (report.count)
            report.source = m_titleSource;
    }
}

void NativeAssets::loadTitlePacks()
{
    // The packs hold the textures, the layouts, the favicon, the models and the fonts, so their time
    // goes to all of them.
    uint64_t started = now();
    size_t archives = 0;
    size_t entries = 0;
    for (const char* pack : kPacks) {
        std::string why;
        readPack(pack, archives, entries, why);
        if (!why.empty()) {
            line("%s %s", m_titleSource.c_str(), why.c_str());
            for (AssetFamily family : { AssetFamily::Texture, AssetFamily::Favicon, AssetFamily::Mii, AssetFamily::Font, AssetFamily::Layout,
                     AssetFamily::Message })
                noteFailure(family, m_titleSource, why);
        }
    }
    for (const char* file : kLooseArcs) {
        std::string path = file;
        size_t slash = path.rfind('/');
        std::string stem = path.substr(slash + 1, path.size() - slash - 5);
        std::vector<uint8_t> packed;
        std::vector<uint8_t> archive;
        std::string why;
        int got = readTitle(titlePath(file), kMaxLooseArc, packed);
        if (got)
            why = status(got);
        else if (inflateBounded(packed.data(), packed.size(), kMaxLooseArcInflated, archive, why)) {
            size_t inside = keepArchive(stem, archive.data(), archive.size());
            archives += inside != 0;
            entries += inside;
        } else
            ++m_titleDecodeErrors;
        if (!why.empty()) {
            noteFailure(AssetFamily::Texture, m_titleSource, path + " " + why);
            if (wanted(AssetFamily::Layout))
                noteFailure(AssetFamily::Layout, m_titleSource, path + " " + why);
        }
    }
    uint64_t packTime = now() - started;
    for (AssetFamily family : { AssetFamily::Texture, AssetFamily::Favicon, AssetFamily::Mii, AssetFamily::Font, AssetFamily::Layout,
             AssetFamily::Message }) {
        AssetFamilyReport& report = m_reports[static_cast<int>(family)];
        report.microseconds += packTime;
        if (report.count)
            report.source = m_titleSource;
    }
    line("%s archives %u, entries %u, %u ms", m_titleSource.c_str(), static_cast<unsigned>(archives), static_cast<unsigned>(entries),
        static_cast<unsigned>(packTime / 1000));
}

void NativeAssets::loadPackedLayouts(AssetFamily family)
{
    // Textures are ui/layouts/<Layout>/timg/*.bflim, a layout's files its blyt/*.bflyt and
    // anim/*.bflan.
    struct Kind {
        const char* folder;
        const char* tail;
        AssetFormat format;
    };
    static const Kind kTextures[] = { { "timg", ".bflim", AssetFormat::Bflim } };
    static const Kind kFiles[] = { { "blyt", ".bflyt", AssetFormat::Bytes }, { "anim", ".bflan", AssetFormat::Bytes } };
    uint64_t started = now();
    std::vector<std::string> layouts;
    int got = m_packedFiles.list("ui/layouts", layouts);
    if (got) {
        noteFailure(family, "packed", "ui/layouts " + status(got));
        return;
    }
    bool textures = family == AssetFamily::Texture;
    for (const std::string& layout : layouts) {
        if (!wantedLayout(family, layout))
            continue;
        const Kind* kinds = textures ? kTextures : kFiles;
        for (size_t index = 0; index < (textures ? std::size(kTextures) : std::size(kFiles)); ++index) {
            const Kind& kind = kinds[index];
            std::string folder = "ui/layouts/" + layout + "/" + kind.folder;
            std::vector<std::string> files;
            if (m_packedFiles.list(folder, files))
                continue;
            for (const std::string& file : files) {
                if (!endsWith(file, kind.tail))
                    continue;
                std::vector<uint8_t> bytes;
                got = m_packedFiles.read(folder + "/" + file, kMaxTexture, bytes);
                if (got) {
                    noteFailure(family, "packed", file + " " + status(got));
                    continue;
                }
                keep("layouts/" + layout + "/" + kind.folder + "/" + file, family, kind.format, false, std::move(bytes));
            }
        }
    }
    m_reports[static_cast<int>(family)].microseconds += now() - started;
}

void NativeAssets::loadPackedSounds()
{
    // The pack sound_pack.py makes: "BSND", a version, a count, then 48 bytes an entry (a name of
    // 32, the rate, the frames, the offset of its samples, 0), and mono 16-bit samples.
    uint64_t started = now();
    std::vector<uint8_t> pack;
    int got = m_packedFiles.read("browser/sounds.bin", kMaxSoundPack, pack);
    if (got) {
        noteFailure(AssetFamily::Sound, "packed", "browser/sounds.bin " + status(got));
        return;
    }
    constexpr size_t kHeader = 12;
    constexpr size_t kEntry = 48;
    if (pack.size() < kHeader || memcmp(pack.data(), "BSND", 4) || be32(pack.data() + 4) != 1 || be32(pack.data() + 8) > 1024
        || pack.size() < kHeader + kEntry * be32(pack.data() + 8)) {
        noteFailure(AssetFamily::Sound, "packed", "browser/sounds.bin isn't a sound pack");
        return;
    }
    AssetFamilyReport& report = m_reports[static_cast<int>(AssetFamily::Sound)];
    uint32_t count = be32(pack.data() + 8);
    for (uint32_t index = 0; index < count; ++index) {
        const uint8_t* entry = pack.data() + kHeader + kEntry * index;
        std::string event(reinterpret_cast<const char*>(entry), strnlen(reinterpret_cast<const char*>(entry), 32));
        uint32_t rate = be32(entry + 32);
        uint32_t frames = be32(entry + 36);
        uint32_t offset = be32(entry + 40);
        if (!rate || !frames || offset > pack.size() || (pack.size() - offset) / 2 < frames)
            continue;
        if (!m_config.sounds.empty() && std::find(m_config.sounds.begin(), m_config.sounds.end(), event) == m_config.sounds.end())
            continue;
        std::string name = "sound/" + event;
        if (m_assets.count(name))
            continue;
        Asset& asset = m_assets[name];
        asset.family = AssetFamily::Sound;
        asset.format = AssetFormat::Pcm16;
        asset.rate = rate;
        asset.samples.resize(frames);
        for (uint32_t i = 0; i < frames; ++i)
            asset.samples[i] = static_cast<int16_t>(be16(pack.data() + offset + 2 * i));
        report.count += 1;
        report.bytes += frames * 2;
    }
    report.microseconds += now() - started;
}

void NativeAssets::loadPackedFile(AssetFamily family, const std::string& name, const std::string& file, size_t cap, AssetFormat format)
{
    uint64_t started = now();
    std::vector<uint8_t> bytes;
    int got = m_packedFiles.read(file, cap, bytes);
    if (got) {
        noteFailure(family, "packed", file + " " + status(got));
        return;
    }
    keep(name, family, format, false, std::move(bytes));
    m_reports[static_cast<int>(family)].microseconds += now() - started;
}

void NativeAssets::loadFromPacked(const std::vector<AssetFamily>& families)
{
    for (AssetFamily family : families) {
        switch (family) {
        case AssetFamily::Texture:
        case AssetFamily::Layout:
            loadPackedLayouts(family);
            break;
        case AssetFamily::Sound:
            loadPackedSounds();
            break;
        case AssetFamily::Skin:
            loadPackedFile(family, "skin", "browser/Skin.dat", kMaxSkin, AssetFormat::Bytes);
            break;
        case AssetFamily::UserCss:
            loadPackedFile(family, "usercss", "browser/UserCss.dat", kMaxText, AssetFormat::Text);
            break;
        case AssetFamily::ErrorPage:
            loadPackedFile(family, "error", "browser/error.html", kMaxText, AssetFormat::Text);
            break;
        case AssetFamily::AudioOnly:
            loadPackedFile(family, "audioonly", "mediaplayer/AudioOnly.gtx", kMaxPicture, AssetFormat::Gtx);
            break;
        case AssetFamily::Favicon:
            loadPackedFile(family, "favicon", "browser/DummyFavicon.png", kMaxPicture, AssetFormat::Png);
            break;
        case AssetFamily::Mii:
            for (const std::string& file : m_config.miiFiles)
                loadPackedFile(family, file, file, kMaxModel, AssetFormat::Bfres);
            break;
        case AssetFamily::Font:
            for (const std::string& file : m_config.fontFiles)
                loadPackedFile(family, file, file, kMaxFont, AssetFormat::Bffnt);
            break;
        case AssetFamily::Message: {
            std::vector<std::string> packs = m_config.messagePacks;
            if (packs.empty())
                packs.assign(std::begin(kMessagePacks), std::end(kMessagePacks));
            for (const std::string& pack : packs)
                loadPackedFile(family, "message/" + pack + "/surf.msbt", "browser/messages/" + pack + ".msbt", kMaxMessage, AssetFormat::Bytes);
            break;
        }
        }
        AssetFamilyReport& report = m_reports[static_cast<int>(family)];
        if (report.count && report.source.empty())
            report.source = "packed";
    }
}

const Asset* NativeAssets::open(const std::string& name) const
{
    auto found = m_assets.find(name);
    return found != m_assets.end() ? &found->second : nullptr;
}

std::vector<std::string> NativeAssets::names(AssetFamily family) const
{
    std::vector<std::string> out;
    for (const auto& [name, asset] : m_assets) {
        if (asset.family == family)
            out.push_back(name);
    }
    return out;
}

bool readBflim(const uint8_t* bytes, size_t size, BflimInfo& info)
{
    // A FLIM header, then an "imag" block of size, width, height, alignment, format, tile mode and
    // swizzle, image size, at the very end.
    struct Format {
        uint8_t flim;
        uint8_t surface;
        uint32_t compMap;
    };
    static const Format kFormats[] = {
        { 0, 0x01, 0x00000005 },
        { 1, 0x01, 0x05050500 },
        { 3, 0x07, 0x00000001 },
        { 5, 0x08, 0x00010205 },
        { 9, 0x1a, 0x00010203 },
        { 12, 0x31, 0x00010203 },
        { 13, 0x32, 0x00010203 },
        { 14, 0x33, 0x00010203 },
        { 15, 0x34, 0x00000005 },
        { 16, 0x34, 0x05050500 },
        { 17, 0x35, 0x00000001 },
    };
    if (size < 0x28)
        return false;
    const uint8_t* header = bytes + size - 0x28;
    const uint8_t* image = bytes + size - 0x14;
    if (memcmp(header, "FLIM", 4) || be16(header + 4) != 0xfeff || memcmp(image, "imag", 4))
        return false;
    uint8_t format = image[14];
    const Format* found = nullptr;
    for (const Format& entry : kFormats) {
        if (entry.flim == format)
            found = &entry;
    }
    if (!found)
        return false;
    info.width = be16(image + 8);
    info.height = be16(image + 10);
    info.alignment = be16(image + 12);
    info.tileMode = image[15] & 0x1f;
    info.swizzle = ((image[15] >> 5) & 7) << 8;
    info.imageSize = be32(image + 16);
    info.surfaceFormat = found->surface;
    info.compMap = found->compMap;
    return info.width && info.height && info.imageSize && info.imageSize <= size - 0x28;
}

} // namespace Present
