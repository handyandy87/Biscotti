#include "Community.h"

#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <utility>

#ifdef __WIIU__
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <malloc.h>
#else
#include <pthread.h>
#endif

namespace Biscotti {
namespace Community {

#ifdef __WIIU__
// CommunityOlv.cpp.
std::unique_ptr<Backend> olvBackend();
#endif

// The post screen and the library behind it want more stack than a socket loop does.
static constexpr size_t kStackSize = 256 * 1024;

const char* revivalName(Revival revival)
{
    switch (revival) {
    case Revival::None:
        return "";
    case Revival::Protaverse:
        return "protaverse";
    case Revival::Juxt:
        return "juxt";
    case Revival::Roseverse:
        return "roseverse";
    }
    return "";
}

const char* refusalName(Refusal refusal)
{
    switch (refusal) {
    case Refusal::None:
        return "";
    case Refusal::Text:
        return "text";
    case Refusal::Topic:
        return "topic";
    case Refusal::SearchKey:
        return "searchKey";
    case Refusal::Busy:
        return "busy";
    case Refusal::Gap:
        return "gap";
    case Refusal::Revival:
        return "revival";
    case Refusal::Community:
        return "community";
    case Refusal::Spoiler:
        return "spoiler";
    case Refusal::Field:
        return "field";
    case Refusal::Unproven:
        return "unproven";
    case Refusal::Unsupported:
        return "unsupported";
    }
    return "community";
}

const Target& Config::target(Revival revival) const
{
    static const Target none;
    switch (revival) {
    case Revival::Roseverse:
        return roseverse;
    case Revival::Juxt:
        return juxt;
    case Revival::Protaverse:
        return protaverse;
    case Revival::None:
        break;
    }
    return none;
}

bool Config::usable() const
{
    return titleId && accessKey && (roseverse.communityId || juxt.communityId || protaverse.communityId);
}

static bool parseNumber(const char* text, int base, uint64_t maximum, uint64_t& value, uint64_t minimum = 0)
{
    if (!text || !*text || *text == '-' || *text == '+' || isspace(static_cast<unsigned char>(*text)))
        return false;
    char* end = nullptr;
    unsigned long long parsed = strtoull(text, &end, base);
    if (*end || parsed > maximum || parsed < minimum)
        return false;
    value = parsed;
    return true;
}

Config configFromEnv(Config base)
{
    uint64_t value = 0;
    if (parseNumber(getenv("WEBKIT_COMMUNITY_TITLE_ID"), 16, UINT64_MAX, value))
        base.titleId = value;
    if (parseNumber(getenv("WEBKIT_COMMUNITY_ACCESS_KEY"), 16, UINT32_MAX, value))
        base.accessKey = static_cast<uint32_t>(value);
    if (parseNumber(getenv("WEBKIT_COMMUNITY_ID_ROSEVERSE"), 10, kCommunityIdMax, value, 1))
        base.roseverse.communityId = static_cast<uint32_t>(value);
    if (parseNumber(getenv("WEBKIT_COMMUNITY_ID_JUXT"), 10, kCommunityIdMax, value, 1))
        base.juxt.communityId = static_cast<uint32_t>(value);
    if (parseNumber(getenv("WEBKIT_COMMUNITY_ID_PROTAVERSE"), 10, kCommunityIdMax, value, 1))
        base.protaverse.communityId = static_cast<uint32_t>(value);
    if (const char* name = getenv("WEBKIT_COMMUNITY_NAME_ROSEVERSE"))
        base.roseverse.name = name;
    if (const char* name = getenv("WEBKIT_COMMUNITY_NAME_JUXT"))
        base.juxt.name = name;
    if (const char* name = getenv("WEBKIT_COMMUNITY_NAME_PROTAVERSE"))
        base.protaverse.name = name;
    return base;
}

// The library takes each of these through a setter on the post's or the portal's parameter. Caps:
// app data is nn::olv::APP_DATA_MAX_SIZE; the URL fits a 256 byte field with its NUL; the image's is
// the Test Client probe's buffer; a post id is 1 to 22 characters. The post's SetWork installs an
// archive as the external binary, so a raw binary has no way in and is refused on both calls. A new
// post has no post id slot in the launch, so postId is for the portal only.
static const FieldSpec kFields[kFieldCount] = {
    { Field::CommunityId, "communityId", true, true, true, 0 },
    { Field::AppData, "appData", true, false, false, 1024 },
    { Field::ExternalUrl, "externalUrl", true, false, false, 255 },
    { Field::ExternalImage, "externalImage", true, false, false, kScreenshotTotalCap },
    { Field::ExternalBinary, "externalBinary", false, false, false, 1024 },
    { Field::PostId, "postId", false, true, false, 22 },
    { Field::Thumbnail, "thumbnail", true, false, false, kThumbnailCap },
    { Field::BodyMemo, "bodyMemo", true, false, false, kMemoWidth * kMemoHeight * 4 },
    { Field::Stamps, "stamps", true, false, false, kStampRawBudget },
    { Field::Feeling, "feeling", true, false, false, kFeelingMax },
    { Field::SearchKeys, "searchKeys", true, false, false, kSearchKeyUnits },
};

const FieldSpec& fieldSpec(Field field)
{
    return kFields[static_cast<unsigned>(field)];
}

const FieldSpec* findField(const std::string& name)
{
    for (auto& spec : kFields) {
        if (name == spec.name)
            return &spec;
    }
    return nullptr;
}

std::string fieldList(uint32_t bits)
{
    std::string out;
    for (auto& spec : kFields) {
        if (!(bits & fieldBit(spec.field)))
            continue;
        if (!out.empty())
            out += ',';
        out += spec.name;
    }
    return out;
}

bool imageOk(const std::vector<uint8_t>& image, size_t jpegCap)
{
    unsigned width = 0, height = 0;
    if (isPng(image.data(), image.size()))
        return image.size() <= kPngCap && pngSize(image.data(), image.size(), width, height) && width == kImageWidth && height == kImageHeight;
    ScreenshotAttachments shot;
    return image.size() <= jpegCap && buildScreenshotAttachments(image.data(), image.size(), nullptr, 0, shot) == AttachmentStatus::Ok;
}

bool thumbnailPairOk(const std::vector<uint8_t>& image, const std::vector<uint8_t>& thumbnail)
{
    if (thumbnail.empty() || thumbnail.size() > kThumbnailCap)
        return false;
    if (isPng(image.data(), image.size())) {
        // The conversion hasn't run, so only the 800x450 picture's own thumbnail size is known.
        JpegInfo info;
        return probeJpeg(thumbnail.data(), thumbnail.size(), info) == JpegProbe::Ok && info.width == 171 && info.height == 96;
    }
    ScreenshotAttachments shot;
    return buildScreenshotAttachments(image.data(), image.size(), thumbnail.data(), thumbnail.size(), shot) == AttachmentStatus::Ok;
}

static bool parseHex(const std::string& text, std::vector<uint8_t>& out)
{
    out.clear();
    if (text.size() % 2)
        return false;
    auto nibble = [](char c) -> int {
        if (c >= '0' && c <= '9')
            return c - '0';
        if (c >= 'a' && c <= 'f')
            return c - 'a' + 10;
        if (c >= 'A' && c <= 'F')
            return c - 'A' + 10;
        return -1;
    };
    out.reserve(text.size() / 2);
    for (size_t i = 0; i < text.size(); i += 2) {
        int high = nibble(text[i]);
        int low = nibble(text[i + 1]);
        if (high < 0 || low < 0) {
            out.clear();
            return false;
        }
        out.push_back(static_cast<uint8_t>(high << 4 | low));
    }
    return true;
}

// Up to kSearchKeySlots comma separated hex strings, each at most the bytes 50 UTF-16 units can
// take in UTF-8. The text's length is checked before any of it is decoded.
static bool parseKeys(const std::string& value, std::vector<std::string>& out)
{
    out.clear();
    constexpr size_t kKeyHex = 2 * 3 * kSearchKeyUnits;
    if (value.size() > kSearchKeySlots * (kKeyHex + 1))
        return false;
    size_t from = 0;
    while (true) {
        size_t comma = value.find(',', from);
        if (comma == std::string::npos)
            comma = value.size();
        if (out.size() == kSearchKeySlots || comma - from > kKeyHex)
            return false;
        std::vector<uint8_t> bytes;
        if (!parseHex(value.substr(from, comma - from), bytes))
            return false;
        out.emplace_back(bytes.begin(), bytes.end());
        if (comma == value.size())
            return true;
        from = comma + 1;
    }
}

// Comma separated side:hex records. The side is 100 or 200, the hex is exactly that many square
// RGBA pixels, there are at most kStampMax records and their pixels add up to at most `budget`
// bytes. All of that is checked from the text's length before a record is decoded.
static bool parseStamps(const std::string& value, std::vector<Extras::Stamp>& out, size_t budget)
{
    out.clear();
    if (value.size() > 2 * budget + kStampMax * 5)
        return false;
    size_t used = 0;
    size_t from = 0;
    while (true) {
        size_t comma = value.find(',', from);
        if (comma == std::string::npos)
            comma = value.size();
        size_t colon = value.find(':', from);
        if (out.size() == kStampMax || colon == std::string::npos || colon > comma)
            return false;
        std::string side = value.substr(from, colon - from);
        unsigned pixels = side == "100" ? kStampSmall : side == "200" ? kStampLarge : 0;
        size_t raw = static_cast<size_t>(pixels) * pixels * 4;
        if (!pixels || comma - colon - 1 != 2 * raw || raw > budget - used)
            return false;
        used += raw;
        Extras::Stamp stamp;
        stamp.side = pixels;
        if (!parseHex(value.substr(colon + 1, comma - colon - 1), stamp.rgba))
            return false;
        out.push_back(std::move(stamp));
        if (comma == value.size())
            return true;
        from = comma + 1;
    }
}

bool parseExtras(const std::string& text, Extras& extras, std::string& field)
{
    extras = { };
    field.clear();
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos)
            end = text.size();
        std::string line = text.substr(at, end - at);
        at = end + 1;
        if (line.empty())
            continue;
        size_t equals = line.find('=');
        std::string name = line.substr(0, equals);
        std::string value = equals == std::string::npos ? std::string() : line.substr(equals + 1);
        field = name;
        if (equals == std::string::npos)
            return false;
        if (name == "unproven") {
            size_t from = 0;
            while (from <= value.size()) {
                size_t comma = value.find(',', from);
                if (comma == std::string::npos)
                    comma = value.size();
                std::string one = value.substr(from, comma - from);
                const FieldSpec* spec = findField(one);
                if (!spec) {
                    field = one;
                    return false;
                }
                extras.unproven |= fieldBit(spec->field);
                from = comma + 1;
            }
            continue;
        }
        const FieldSpec* spec = findField(name);
        if (!spec || extras.has(spec->field))
            return false;
        extras.given |= fieldBit(spec->field);
        bool parsed = true;
        switch (spec->field) {
        case Field::CommunityId: {
            uint64_t number = 0;
            parsed = parseNumber(value.c_str(), 10, kCommunityIdMax, number) && number;
            extras.communityId = static_cast<uint32_t>(number);
            break;
        }
        case Field::AppData:
            parsed = parseHex(value, extras.appData);
            break;
        case Field::ExternalImage:
            parsed = parseHex(value, extras.externalImage);
            break;
        case Field::ExternalBinary:
            parsed = parseHex(value, extras.externalBinary);
            break;
        case Field::ExternalUrl:
            extras.externalUrl = value;
            break;
        case Field::PostId:
            extras.postId = value;
            break;
        case Field::Thumbnail:
            parsed = value.size() <= 2 * spec->cap && parseHex(value, extras.thumbnail);
            break;
        case Field::BodyMemo:
            parsed = value.size() == 2 * spec->cap && parseHex(value, extras.bodyMemo);
            break;
        case Field::Feeling: {
            uint64_t number = 0;
            parsed = parseNumber(value.c_str(), 10, kFeelingMax, number);
            extras.feeling = static_cast<unsigned>(number);
            break;
        }
        case Field::SearchKeys:
            parsed = parseKeys(value, extras.searchKeys);
            break;
        case Field::Stamps:
            parsed = parseStamps(value, extras.stamps, spec->cap);
            break;
        }
        if (!parsed)
            return false;
    }
    field.clear();
    return true;
}

// Whether one given field's value is within what the library takes.
static bool fieldValueOk(const Extras& extras, const FieldSpec& spec)
{
    switch (spec.field) {
    case Field::CommunityId:
        return extras.communityId != 0 && extras.communityId <= kCommunityIdMax;
    case Field::AppData:
        return !extras.appData.empty() && extras.appData.size() <= spec.cap;
    case Field::ExternalBinary:
        return !extras.externalBinary.empty() && extras.externalBinary.size() <= spec.cap;
    case Field::ExternalImage:
        return imageOk(extras.externalImage, spec.cap);
    case Field::ExternalUrl:
        if (extras.externalUrl.empty() || extras.externalUrl.size() > spec.cap)
            return false;
        // Printable ASCII with no space, which is what a char* URL field can hold as is.
        for (unsigned char c : extras.externalUrl) {
            if (c < 0x21 || c > 0x7e)
                return false;
        }
        return true;
    case Field::Thumbnail:
        return !extras.thumbnail.empty() && extras.thumbnail.size() <= spec.cap;
    case Field::BodyMemo:
        return extras.bodyMemo.size() == spec.cap;
    case Field::Feeling:
        return feelingOk(extras.feeling);
    case Field::SearchKeys: {
        if (extras.searchKeys.empty() || extras.searchKeys.size() > kSearchKeySlots)
            return false;
        for (size_t slot = 0; slot < extras.searchKeys.size(); ++slot) {
            std::vector<uint16_t> units;
            const std::string& key = extras.searchKeys[slot];
            if (key.find('\0') != std::string::npos || !utf8ToUtf16(key, units) || !searchKeyOk(static_cast<unsigned>(slot), units.size()) || units.empty())
                return false;
        }
        return true;
    }
    case Field::Stamps: {
        if (extras.stamps.empty() || extras.stamps.size() > kStampMax)
            return false;
        size_t used = 0;
        for (auto& stamp : extras.stamps) {
            if ((stamp.side != kStampSmall && stamp.side != kStampLarge) || stamp.rgba.size() != static_cast<size_t>(stamp.side) * stamp.side * 4
                || stamp.rgba.size() > spec.cap - used)
                return false;
            used += stamp.rgba.size();
        }
        return true;
    }
    case Field::PostId:
        if (extras.postId.empty() || extras.postId.size() > spec.cap)
            return false;
        for (unsigned char c : extras.postId) {
            if (!isalnum(c) && c != '-' && c != '_')
                return false;
        }
        return true;
    }
    return false;
}

Refusal checkExtras(const Extras& extras, Call call, std::string& field, const std::string& scalarKey, const std::string& text)
{
    field = extras.badField;
    if (!field.empty())
        return Refusal::Field;
    for (auto& spec : kFields) {
        if (!extras.has(spec.field))
            continue;
        field = spec.name;
        if (call == Call::Post ? !spec.post : !spec.open)
            return Refusal::Field;
        if (!fieldValueOk(extras, spec))
            return Refusal::Field;
        if (spec.field == Field::SearchKeys && !scalarKey.empty())
            return Refusal::Field;
        if (spec.field == Field::BodyMemo && !text.empty())
            return Refusal::Field;
        if (spec.field == Field::Thumbnail && (!extras.has(Field::ExternalImage) || !thumbnailPairOk(extras.externalImage, extras.thumbnail)))
            return Refusal::Field;
        if (!spec.proven && !(extras.unproven & fieldBit(spec.field)))
            return Refusal::Unproven;
    }
    field.clear();
    return Refusal::None;
}

bool utf8ToUtf16(const std::string& text, std::vector<uint16_t>& out)
{
    out.clear();
    size_t i = 0;
    while (i < text.size()) {
        uint8_t lead = static_cast<uint8_t>(text[i]);
        uint32_t code;
        size_t extra;
        uint32_t minimum;
        if (lead < 0x80) {
            code = lead;
            extra = 0;
            minimum = 0;
        } else if (lead >= 0xc2 && lead < 0xe0) {
            code = lead & 0x1f;
            extra = 1;
            minimum = 0x80;
        } else if (lead >= 0xe0 && lead < 0xf0) {
            code = lead & 0x0f;
            extra = 2;
            minimum = 0x800;
        } else if (lead >= 0xf0 && lead < 0xf5) {
            code = lead & 0x07;
            extra = 3;
            minimum = 0x10000;
        } else {
            out.clear();
            return false;
        }
        if (extra && i + extra >= text.size()) {
            out.clear();
            return false;
        }
        for (size_t k = 1; k <= extra; ++k) {
            uint8_t next = static_cast<uint8_t>(text[i + k]);
            if ((next & 0xc0) != 0x80) {
                out.clear();
                return false;
            }
            code = (code << 6) | (next & 0x3f);
        }
        // Overlong, a surrogate, past U+10FFFF, or a NUL, which would cut the string the screen reads.
        if (code < minimum || (code >= 0xd800 && code < 0xe000) || code > 0x10ffff || !code) {
            out.clear();
            return false;
        }
        if (code >= 0x10000) {
            code -= 0x10000;
            out.push_back(static_cast<uint16_t>(0xd800 + (code >> 10)));
            out.push_back(static_cast<uint16_t>(0xdc00 + (code & 0x3ff)));
        } else
            out.push_back(static_cast<uint16_t>(code));
        i += extra + 1;
    }
    return true;
}

// Backends.

namespace {

class NullBackend : public Backend {
public:
    const char* name() const override { return "null"; }
    Revival revival() override { return Revival::None; }
    Reply post(uint64_t, uint32_t, uint32_t, const Post&) override { return { Outcome::Failed, "library" }; }
    bool returnWaiting() override { return false; }
    Returned collect() override { return { }; }
    Reply open(uint64_t, uint32_t, uint32_t, const Extras&) override { return { Outcome::Failed, "library" }; }
};

} // namespace

std::unique_ptr<Backend> nullBackend()
{
    return std::make_unique<NullBackend>();
}

Revival FakeBackend::revival()
{
    std::lock_guard<std::mutex> hold(m_lock);
    ++m_detections;
    return m_revival;
}

Reply FakeBackend::post(uint64_t titleId, uint32_t accessKey, uint32_t communityId, const Post& post)
{
    unsigned delay;
    {
        std::unique_lock<std::mutex> hold(m_lock);
        if (post.spoiler && !m_spoilerFlag)
            return { Outcome::Refused, refusalName(Refusal::Spoiler) };
        if (uint32_t refused = post.extras.given & m_unsupported)
            return unsupportedReply(refused);
        ++m_posts;
        m_lastPost = post;
        m_lastExtras = post.extras;
        m_lastTitleId = titleId;
        m_lastAccessKey = accessKey;
        m_lastCommunityId = communityId;
        m_changed.notify_all();
        m_changed.wait(hold, [this] { return !m_hold; });
        delay = m_delayMs;
    }
    if (delay)
        std::this_thread::sleep_for(std::chrono::milliseconds(delay));
    if (canceled())
        return { Outcome::Canceled, "" };
    bool trip;
    Reply reply;
    {
        std::unique_lock<std::mutex> hold(m_lock);
        ++m_launches;
        m_changed.notify_all();
        m_changed.wait(hold, [this] { return !m_launchHold; });
        reply = m_reply;
        trip = reply.outcome == Outcome::Launched && !m_manualTrip;
        if (trip)
            arrive();
    }
    if (trip) {
        noteForeground(false);
        noteForeground(true);
    }
    reply.passed = post.extras.given;
    return reply;
}

void FakeBackend::arrive()
{
    m_waiting = true;
    m_arrived = { };
    m_arrived.read = true;
    m_arrived.result = m_returnResult;
    if (!m_returnPostId.empty())
        m_arrived.postId = m_returnPostId;
    else if (m_returnWithId) {
        // New across the process, like a real post's, so no two fakes give the same one.
        static std::atomic<unsigned> made { 0 };
        m_arrived.postId = "fake-post-" + std::to_string(++made);
    }
}

bool FakeBackend::returnWaiting()
{
    std::lock_guard<std::mutex> hold(m_lock);
    return m_waiting;
}

Returned FakeBackend::collect()
{
    std::lock_guard<std::mutex> hold(m_lock);
    ++m_collects;
    return m_waiting ? m_arrived : Returned { };
}

void FakeBackend::comeBack()
{
    std::lock_guard<std::mutex> hold(m_lock);
    arrive();
}

void FakeBackend::setReturn(uint32_t result, bool withPostId)
{
    std::lock_guard<std::mutex> hold(m_lock);
    m_returnResult = result;
    m_returnWithId = withPostId;
    m_returnPostId.clear();
}

void FakeBackend::setReturnPostId(std::string postId)
{
    std::lock_guard<std::mutex> hold(m_lock);
    m_returnPostId = std::move(postId);
}

void FakeBackend::setManualTrip(bool manual)
{
    std::lock_guard<std::mutex> hold(m_lock);
    m_manualTrip = manual;
}

unsigned FakeBackend::collects() const
{
    std::lock_guard<std::mutex> hold(m_lock);
    return m_collects;
}

Reply FakeBackend::unsupportedReply(uint32_t refused)
{
    Reply reply { Outcome::Refused, refusalName(Refusal::Unsupported) };
    reply.unsupported = refused;
    std::string names = fieldList(refused);
    reply.field = names.substr(0, names.find(','));
    return reply;
}

Reply FakeBackend::open(uint64_t titleId, uint32_t accessKey, uint32_t communityId, const Extras& extras)
{
    std::lock_guard<std::mutex> hold(m_lock);
    if (uint32_t refused = extras.given & m_unsupported)
        return unsupportedReply(refused);
    ++m_opens;
    m_lastExtras = extras;
    m_lastTitleId = titleId;
    m_lastAccessKey = accessKey;
    m_lastCommunityId = communityId;
    m_changed.notify_all();
    Reply reply = m_reply;
    if (reply.outcome == Outcome::Launched)
        reply.outcome = Outcome::Opened;
    reply.passed = extras.given;
    return reply;
}

void FakeBackend::setUnsupported(uint32_t fields)
{
    std::lock_guard<std::mutex> hold(m_lock);
    m_unsupported = fields;
}

unsigned FakeBackend::opens() const
{
    std::lock_guard<std::mutex> hold(m_lock);
    return m_opens;
}

Extras FakeBackend::lastExtras() const
{
    std::lock_guard<std::mutex> hold(m_lock);
    return m_lastExtras;
}

void FakeBackend::setSpoilerFlag(bool can)
{
    std::lock_guard<std::mutex> hold(m_lock);
    m_spoilerFlag = can;
}

void FakeBackend::setRevival(Revival revival)
{
    std::lock_guard<std::mutex> hold(m_lock);
    m_revival = revival;
}

void FakeBackend::setReply(Reply reply)
{
    std::lock_guard<std::mutex> hold(m_lock);
    m_reply = std::move(reply);
}

void FakeBackend::setDelayMs(unsigned delay)
{
    std::lock_guard<std::mutex> hold(m_lock);
    m_delayMs = delay;
}

void FakeBackend::hold(bool on)
{
    std::lock_guard<std::mutex> hold(m_lock);
    m_hold = on;
}

void FakeBackend::holdLaunch(bool on)
{
    std::lock_guard<std::mutex> hold(m_lock);
    m_launchHold = on;
}

void FakeBackend::release()
{
    std::lock_guard<std::mutex> hold(m_lock);
    m_hold = false;
    m_launchHold = false;
    m_changed.notify_all();
}

unsigned FakeBackend::posts() const
{
    std::lock_guard<std::mutex> hold(m_lock);
    return m_posts;
}

unsigned FakeBackend::detections() const
{
    std::lock_guard<std::mutex> hold(m_lock);
    return m_detections;
}

bool FakeBackend::prepare(uint64_t, uint32_t)
{
    std::unique_lock<std::mutex> hold(m_lock);
    ++m_prepares;
    m_changed.notify_all();
    while (m_prepareHold) {
        hold.unlock();
        if (canceled())
            return false;
        hold.lock();
        m_changed.wait_for(hold, std::chrono::milliseconds(5));
    }
    return m_prepared;
}

void FakeBackend::holdPrepare(bool on)
{
    std::lock_guard<std::mutex> hold(m_lock);
    m_prepareHold = on;
}

void FakeBackend::releasePrepare()
{
    std::lock_guard<std::mutex> hold(m_lock);
    m_prepareHold = false;
    m_changed.notify_all();
}

void FakeBackend::setPrepared(bool prepared)
{
    std::lock_guard<std::mutex> hold(m_lock);
    m_prepared = prepared;
}

unsigned FakeBackend::prepares() const
{
    std::lock_guard<std::mutex> hold(m_lock);
    return m_prepares;
}

bool FakeBackend::waitForPrepares(unsigned count, unsigned timeoutMs)
{
    std::unique_lock<std::mutex> hold(m_lock);
    return m_changed.wait_for(hold, std::chrono::milliseconds(timeoutMs), [&] { return m_prepares >= count; });
}

Post FakeBackend::lastPost() const
{
    std::lock_guard<std::mutex> hold(m_lock);
    return m_lastPost;
}

uint64_t FakeBackend::lastTitleId() const
{
    std::lock_guard<std::mutex> hold(m_lock);
    return m_lastTitleId;
}

uint32_t FakeBackend::lastAccessKey() const
{
    std::lock_guard<std::mutex> hold(m_lock);
    return m_lastAccessKey;
}

uint32_t FakeBackend::lastCommunityId() const
{
    std::lock_guard<std::mutex> hold(m_lock);
    return m_lastCommunityId;
}

bool FakeBackend::waitForPosts(unsigned count, unsigned timeoutMs)
{
    std::unique_lock<std::mutex> hold(m_lock);
    return m_changed.wait_for(hold, std::chrono::milliseconds(timeoutMs), [&] { return m_posts >= count; });
}

bool FakeBackend::waitForLaunches(unsigned count, unsigned timeoutMs)
{
    std::unique_lock<std::mutex> hold(m_lock);
    return m_changed.wait_for(hold, std::chrono::milliseconds(timeoutMs), [&] { return m_launches >= count; });
}

std::unique_ptr<Backend> systemBackend()
{
    const char* kind = getenv("WEBKIT_COMMUNITY_BACKEND");
    if (kind && !strcmp(kind, "null"))
        return nullBackend();
    if (kind && !strcmp(kind, "fake")) {
        auto fake = std::make_unique<FakeBackend>();
        const char* result = getenv("WEBKIT_COMMUNITY_FAKE_RESULT");
        // cancelled: the screen comes back with the result a cancel and most failures share.
        if (result && !strcmp(result, "cancelled"))
            fake->setReturn(0xA1109680u, false);
        else if (result && !strcmp(result, "failed"))
            fake->setReply({ Outcome::Failed, "screen" });
        // About as long as a user takes to reach the post button.
        fake->setDelayMs(1500);
        return fake;
    }
#ifdef __WIIU__
    return olvBackend();
#else
    return nullBackend();
#endif
}

// The thread: a Cafe OS thread on the console, with a stack of its own and any core, and a pthread
// elsewhere. Not std::thread, since WebKit builds without exceptions and a thread that won't start
// has to come back as false.
struct Service::Thread {
    std::function<void()> body;
#ifdef __WIIU__
    OSThread thread { };
    uint8_t* stack { nullptr };

    static int entry(int, const char** self)
    {
        static_cast<Thread*>(static_cast<void*>(const_cast<char**>(self)))->body();
        return 0;
    }

    // Whether the thread has ended, waiting up to ms for it. Leaves the thread and its stack alone.
    bool endedWithin(unsigned ms)
    {
        OSTime start = OSGetSystemTime();
        while (!OSIsThreadTerminated(&thread)) {
            if (OSTicksToMilliseconds(OSGetSystemTime() - start) >= ms)
                return false;
            OSSleepTicks(OSMillisecondsToTicks(1));
        }
        return true;
    }

    // For a thread left to the process's end: its stack is never freed.
    void leave() { }

    bool start()
    {
        stack = static_cast<uint8_t*>(memalign(16, kStackSize));
        if (!stack)
            return false;
        if (!OSCreateThread(&thread, entry, 1, reinterpret_cast<char*>(this), stack + kStackSize, kStackSize, 16, OS_THREAD_ATTRIB_AFFINITY_ANY)) {
            free(stack);
            stack = nullptr;
            return false;
        }
        OSSetThreadName(&thread, "Community");
        OSResumeThread(&thread);
        return true;
    }

    void join()
    {
        OSJoinThread(&thread, nullptr);
        free(stack);
        stack = nullptr;
    }
#else
    pthread_t thread { };
    std::atomic<bool> ended { false };

    static void* entry(void* self)
    {
        auto* thread = static_cast<Thread*>(self);
        thread->body();
        thread->ended = true;
        return nullptr;
    }

    // Whether the thread has ended, waiting up to ms for it.
    bool endedWithin(unsigned ms)
    {
        auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        while (!ended.load()) {
            if (std::chrono::steady_clock::now() >= until)
                return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return true;
    }

    void leave() { pthread_detach(thread); }

    bool start()
    {
        pthread_attr_t attributes;
        pthread_attr_init(&attributes);
        pthread_attr_setstacksize(&attributes, kStackSize);
        bool started = !pthread_create(&thread, &attributes, entry, this);
        pthread_attr_destroy(&attributes);
        return started;
    }

    void join() { pthread_join(thread, nullptr); }
#endif
};

// Everything the thread and the caller share.
struct State {
    std::mutex lock;
    std::unique_ptr<Backend> backend;
    Config config;
    Limits limits;
    Service::Clock clock;
    std::function<void(const std::string&)> log;
    PngDecoder pngDecoder { systemPngDecoder() };
    Revival revival { Revival::None };
    // A thread is alive and will look for work before it leaves.
    bool running { false };
    // A post is waiting for the thread or open in the post screen.
    bool postOpen { false };
    bool havePending { false };
    unsigned pendingRequest { 0 };
    Call pendingCall { Call::Post };
    // The process's release count when the pending call was asked for.
    uint64_t pendingReleases { 0 };
    // The clock when the pending call was taken.
    uint64_t pendingSince { 0 };
    Post pending;
    bool wantDetect { false };
    // Backend::prepare is wanted, and has answered true once.
    bool wantPrepare { false };
    bool prepared { false };
    bool backendLogged { false };
    std::vector<Result> results;
    bool hasLast { false };
    uint64_t lastEnd { 0 };
    // The Service is going: a wait for the post screen ends.
    std::atomic<bool> stopping { false };
    // While the thread has a call that hasn't reached the screen yet, the release count it was asked
    // for at. A release since, or no foreground, stops it.
    std::atomic<bool> guarding { false };
    std::atomic<uint64_t> requestReleases { 0 };

    void say(const std::string& line)
    {
        if (log)
            log("community: " + line);
    }
};

// What the process has one of. The library keeps one staging area and one result latch, so one post
// or open is out at a time across every Service. acquires counts ProcUI's acquires, which the wait for
// the post screen's answer goes by. Taken after a State's lock, never before it.
struct Process {
    std::mutex lock;
    std::condition_variable changed;
    const State* owner { nullptr };
    uint64_t releases { 0 };
    uint64_t acquires { 0 };
    std::atomic<bool> exiting { false };
    std::atomic<bool> foreground { true };
    // Service threads whose body hasn't finished.
    unsigned workers { 0 };
    // The id the last confirmed post came back with.
    std::string lastPostId;
};

// Never destroyed, so a thread ~Service left running still has it after the app's statics go.
static Process& process()
{
    static Process& shared = *new Process;
    return shared;
}

void noteExiting(bool exiting)
{
    Process& p = process();
    std::lock_guard<std::mutex> hold(p.lock);
    p.exiting = exiting;
    p.changed.notify_all();
}

bool exiting()
{
    return process().exiting.load();
}

void noteForeground(bool acquired)
{
    Process& p = process();
    std::lock_guard<std::mutex> hold(p.lock);
    p.foreground = acquired;
    if (acquired)
        ++p.acquires;
    else
        ++p.releases;
    p.changed.notify_all();
}

bool inForeground()
{
    return process().foreground.load();
}

static uint64_t releasesSoFar()
{
    Process& p = process();
    std::lock_guard<std::mutex> hold(p.lock);
    return p.releases;
}

static void beginWorker()
{
    Process& p = process();
    std::lock_guard<std::mutex> hold(p.lock);
    ++p.workers;
}

static void endWorker()
{
    Process& p = process();
    std::lock_guard<std::mutex> hold(p.lock);
    --p.workers;
    p.changed.notify_all();
}

bool drainWorkers(unsigned waitMs)
{
    noteExiting();
    Process& p = process();
    std::unique_lock<std::mutex> hold(p.lock);
    return p.changed.wait_for(hold, std::chrono::milliseconds(waitMs), [&] { return !p.workers; });
}

static bool claim(const State* state)
{
    Process& p = process();
    std::lock_guard<std::mutex> hold(p.lock);
    if (p.owner)
        return false;
    p.owner = state;
    return true;
}

static void unclaim(const State* state)
{
    Process& p = process();
    std::lock_guard<std::mutex> hold(p.lock);
    if (p.owner == state)
        p.owner = nullptr;
}

static uint64_t acquiresSoFar()
{
    Process& p = process();
    std::lock_guard<std::mutex> hold(p.lock);
    return p.acquires;
}

static void sayLocked(State& s, const std::string& line)
{
    std::lock_guard<std::mutex> hold(s.lock);
    s.say(line);
}

static std::string hex32(uint32_t value)
{
    char text[11];
    snprintf(text, sizeof(text), "0x%08X", static_cast<unsigned>(value));
    return text;
}

// After a launch: waits for an acquire counted after the launch was sent, then reads the answer when
// it's in the app's arguments. An acquire without one waits for the next, and more than one acquire
// before the thread looks is one look. The answer is read once. A Service that goes ends the wait.
static void awaitReturn(State& s, uint64_t seen, Result& result)
{
    Process& p = process();
    result.result = "failed";
    result.reason = "screen";
    result.outcome = "ended-without-post";
    for (;;) {
        {
            std::unique_lock<std::mutex> hold(p.lock);
            p.changed.wait(hold, [&] { return p.acquires != seen || s.stopping.load() || p.exiting.load(); });
            if (s.stopping.load() || p.exiting.load()) {
                hold.unlock();
                sayLocked(s, "stopped waiting for the post screen, its answer is dropped");
                return;
            }
            seen = p.acquires;
        }
        if (s.backend->returnWaiting())
            break;
        sayLocked(s, "back in the foreground with no answer from the post screen, still waiting");
    }
    Returned returned = s.backend->collect();
    result.hasRawResult = returned.read;
    result.rawResult = returned.result;
    bool posted;
    bool repeated;
    {
        std::lock_guard<std::mutex> hold(p.lock);
        repeated = !returned.postId.empty() && returned.postId == p.lastPostId;
        posted = confirmsPost(returned, p.lastPostId);
        if (posted)
            p.lastPostId = returned.postId;
    }
    sayLocked(s, std::string("the post screen answered ") + (returned.read ? hex32(returned.result) : "nothing, no result getter")
            + (returned.postId.empty() ? ", no post id" : repeated ? ", the last post's id again" : ", a post id"));
    if (posted) {
        result.result = "posted";
        result.reason.clear();
        result.outcome = "posted";
        result.postId = returned.postId;
    }
}

static uint64_t systemNowMs()
{
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

static size_t unitCount(const std::string& text)
{
    std::vector<uint16_t> units;
    utf8ToUtf16(text, units);
    return units.size();
}

// A PNG externalImage becomes the JPEG the post screen takes, on the service's thread. True when
// there was nothing to convert or it converted; false with the reason logged otherwise.
static bool pngToJpeg(State& s, Extras& extras)
{
    std::vector<uint8_t>& image = extras.externalImage;
    if (!isPng(image.data(), image.size()))
        return true;
    PngDecoder decoder;
    {
        std::lock_guard<std::mutex> hold(s.lock);
        decoder = s.pngDecoder;
    }
    uint64_t start = systemNowMs();
    Chip chip = chipToJpeg(image.data(), image.size(), decoder);
    unsigned ms = static_cast<unsigned>(systemNowMs() - start);
    std::lock_guard<std::mutex> hold(s.lock);
    if (chip.status != ChipStatus::Converted) {
        s.say(std::string("post: image not converted, ") + chipStatusNote(chip.status) + " (" + std::to_string(image.size()) + " byte png, "
            + std::to_string(ms) + " ms)");
        return false;
    }
    s.say("post: image converted png -> jpeg " + std::to_string(chip.jpeg.size()) + " bytes q=" + std::to_string(chip.quality) + " in "
        + std::to_string(ms) + " ms");
    image.swap(chip.jpeg);
    return true;
}

// A call the app's exit, the Service going, or a release of the foreground stopped before any screen
// opened.
static void cancel(State& s, Call call, Result& result)
{
    result.result = "cancelled";
    result.reason.clear();
    const char* why = exiting() ? "the app is exiting" : s.stopping.load() ? "the page's view is going" : "the app left the foreground before the screen";
    sayLocked(s, std::string(call == Call::Open ? "open" : "post") + " canceled, " + why);
}

// The thread's whole life: find the revival if it's wanted, take the post that's waiting, and go when
// there is none. The check for a waiting post and the flag that the thread is leaving are one step
// under the lock, so a post() either hands over to this thread or starts the next one.
static void work(const std::shared_ptr<State>& state)
{
    State& s = *state;
    {
        std::lock_guard<std::mutex> hold(s.lock);
        if (!s.backendLogged) {
            s.backendLogged = true;
            s.say(std::string("backend ") + s.backend->name());
            if (!strcmp(s.backend->name(), "fake"))
                s.say("fake backend: nothing here reaches a Miiverse");
        }
    }
    for (;;) {
        bool detect;
        {
            std::lock_guard<std::mutex> hold(s.lock);
            detect = s.revival == Revival::None && (s.wantDetect || s.havePending);
            s.wantDetect = false;
        }
        if (detect) {
            Revival found = s.backend->revival();
            std::lock_guard<std::mutex> hold(s.lock);
            if (found != Revival::None)
                s.revival = found;
            s.say(std::string("revival ") + (found == Revival::None ? "none" : revivalName(found)));
        }
        bool setUp;
        {
            std::lock_guard<std::mutex> hold(s.lock);
            setUp = s.wantPrepare && !s.prepared && s.revival != Revival::None;
            s.wantPrepare = false;
        }
        // Not in the background: the post's own setup tries again on the first tap.
        if (setUp && s.backend->canceled()) {
            sayLocked(s, "setup skipped, the app is exiting or the view is going");
        } else if (setUp && !inForeground()) {
            sayLocked(s, "setup put off, the app isn't in the foreground");
        } else if (setUp) {
            uint64_t start = systemNowMs();
            bool ready = s.backend->prepare(s.config.titleId, s.config.accessKey);
            std::lock_guard<std::mutex> hold(s.lock);
            s.prepared = ready;
            s.say(std::string("setup ahead of the first post ") + (ready ? "ready" : "not ready") + " in " + std::to_string(systemNowMs() - start) + " ms");
        }

        unsigned request;
        Call call;
        Post post;
        Revival revival;
        {
            std::lock_guard<std::mutex> hold(s.lock);
            if (!s.havePending) {
                s.running = false;
                return;
            }
            s.havePending = false;
            request = s.pendingRequest;
            call = s.pendingCall;
            post = std::move(s.pending);
            revival = s.revival;
            s.requestReleases = s.pendingReleases;
            s.guarding = true;
        }

        Result result;
        result.request = request;
        bool launched = false;
        // The page's community when it gave one, the Config's for the revival otherwise.
        uint32_t communityId = post.extras.has(Field::CommunityId) ? post.extras.communityId : s.config.target(revival).communityId;
        if (revival == Revival::None) {
            result.result = "refused";
            result.reason = refusalName(Refusal::Revival);
        } else if (!s.config.titleId || !s.config.accessKey || !communityId || communityId > kCommunityIdMax) {
            result.result = "refused";
            result.reason = refusalName(Refusal::Community);
        } else if (s.backend->canceled()) {
            cancel(s, call, result);
        } else if (call == Call::Post && post.extras.has(Field::ExternalImage) && !pngToJpeg(s, post.extras)) {
            result.result = "refused";
            result.reason = refusalName(Refusal::Field);
            result.field = fieldSpec(Field::ExternalImage).name;
        } else if (call == Call::Post && post.extras.has(Field::Thumbnail) && !thumbnailPairOk(post.extras.externalImage, post.extras.thumbnail)) {
            // A PNG's pair is checked again here, now that the converted JPEG's size and header are known.
            result.result = "refused";
            result.reason = refusalName(Refusal::Field);
            result.field = fieldSpec(Field::Thumbnail).name;
        } else if (s.backend->canceled()) {
            // A release while the picture converted.
            cancel(s, call, result);
        } else {
            // Counted before the launch, so an acquire that comes while the launch call runs counts.
            uint64_t acquires = acquiresSoFar();
            Reply reply = call == Call::Open ? s.backend->open(s.config.titleId, s.config.accessKey, communityId, post.extras)
                                             : s.backend->post(s.config.titleId, s.config.accessKey, communityId, post);
            // Past the launch the post screen's own release is expected, so nothing stops the wait.
            s.guarding = false;
            result.field = reply.field;
            result.passed = reply.passed;
            result.unsupported = reply.unsupported;
            switch (reply.outcome) {
            case Outcome::Launched:
                if (call == Call::Post) {
                    launched = true;
                    sayLocked(s, "post sent to the post screen, waiting for it to come back");
                    awaitReturn(s, acquires, result);
                } else {
                    result.result = "opened";
                }
                break;
            case Outcome::Opened:
                result.result = call == Call::Open ? "opened" : "failed";
                if (call == Call::Post)
                    result.reason = "screen";
                break;
            case Outcome::Failed:
                result.result = "failed";
                result.reason = reply.reason.empty() ? "screen" : reply.reason;
                break;
            case Outcome::Refused:
                result.result = "refused";
                result.reason = reply.reason;
                break;
            case Outcome::Canceled:
                cancel(s, call, result);
                break;
            }
        }
        s.guarding = false;
        unclaim(&s);
        std::lock_guard<std::mutex> hold(s.lock);
        // Every post that reached the post screen counts, whatever came back: a cancel and a failure
        // answer the same. A refusal, a failure before the launch and an open don't.
        if (call == Call::Post && launched) {
            s.hasLast = true;
            s.lastEnd = s.clock();
        }
        std::string extras = fieldList(result.passed);
        std::string refused = fieldList(result.unsupported);
        s.say(std::string(call == Call::Open ? "open " : "post ") + result.result + (result.reason.empty() ? "" : " (" + result.reason + ")")
            + " revival=" + (revival == Revival::None ? "none" : revivalName(revival))
            + (call == Call::Post ? " len=" + std::to_string(unitCount(post.text)) : std::string())
            + (extras.empty() ? "" : " extras=" + extras) + (refused.empty() ? "" : " unsupported=" + refused));
        s.results.push_back(std::move(result));
        s.postOpen = false;
    }
}

Service::Service(Config config, Limits limits, BackendFactory factory, Clock clock)
    : m_config(std::move(config))
    , m_limits(limits)
    , m_state(std::make_shared<State>())
{
    m_state->backend = factory();
    if (!m_state->backend)
        m_state->backend = nullBackend();
    m_state->config = m_config;
    m_state->limits = limits;
    m_state->clock = clock ? std::move(clock) : Clock(systemNowMs);
    // The backend lives in the State, so the plain pointer lasts as long as it does.
    State* state = m_state.get();
    m_state->backend->setCanceled([state] {
        if (state->stopping.load() || exiting())
            return true;
        return state->guarding.load() && (!inForeground() || releasesSoFar() != state->requestReleases.load());
    });
}

Service::~Service()
{
    m_state->stopping = true;
    {
        Process& p = process();
        std::lock_guard<std::mutex> hold(p.lock);
        p.changed.notify_all();
    }
    if (!m_thread)
        return;
    bool ended = m_thread->endedWithin(kStopMs);
    if (!ended && !exiting()) {
        sayLocked(*m_state, "view going: waiting for the community thread, it's in a library call");
        while (!ended && !exiting())
            ended = m_thread->endedWithin(kStopMs);
        // The exit began while it waited.
        if (!ended)
            ended = m_thread->endedWithin(kStopMs);
        if (ended)
            sayLocked(*m_state, "view going: the community thread ended");
    }
    if (!ended) {
        sayLocked(*m_state, "exit: community thread still running after " + std::to_string(kStopMs) + " ms, left to finish on its own");
        // Its body holds the State and the backend, and its stack is under it, so none of it is freed.
        m_thread->leave();
        m_thread.release();
        return;
    }
    join();
}

void Service::setLog(std::function<void(const std::string&)> log)
{
    std::lock_guard<std::mutex> hold(m_state->lock);
    m_state->log = std::move(log);
}

void Service::setPngDecoder(PngDecoder decoder)
{
    std::lock_guard<std::mutex> hold(m_state->lock);
    m_state->pngDecoder = decoder;
}

void Service::join()
{
    if (m_thread)
        m_thread->join();
    m_thread = nullptr;
}

// With the state's running already set by the caller, which holds the lock no longer.
bool Service::startThread()
{
    join();
    auto thread = std::make_unique<Thread>();
    auto state = m_state;
    thread->body = [state] {
        work(state);
        endWorker();
    };
    beginWorker();
    if (!thread->start()) {
        endWorker();
        std::lock_guard<std::mutex> hold(m_state->lock);
        m_state->running = false;
        return false;
    }
    m_thread = std::move(thread);
    return true;
}

void Service::prepare()
{
    if (!m_config.usable() || exiting())
        return;
    bool start;
    {
        std::lock_guard<std::mutex> hold(m_state->lock);
        if (m_state->revival != Revival::None && m_state->prepared)
            return;
        if (m_state->revival == Revival::None)
            m_state->wantDetect = true;
        m_state->wantPrepare = true;
        start = !m_state->running;
        if (start)
            m_state->running = true;
    }
    if (start && !startThread()) {
        std::lock_guard<std::mutex> hold(m_state->lock);
        m_state->say("no thread for the revival check");
    }
    if (m_onActive)
        m_onActive();
}

Revival Service::revival() const
{
    std::lock_guard<std::mutex> hold(m_state->lock);
    return m_state->revival;
}

std::string Service::name() const
{
    std::lock_guard<std::mutex> hold(m_state->lock);
    return m_config.target(m_state->revival).name;
}

bool Service::active() const
{
    std::lock_guard<std::mutex> hold(m_state->lock);
    return m_state->running || m_state->postOpen || !m_state->results.empty();
}

bool Service::pending() const
{
    std::lock_guard<std::mutex> hold(m_state->lock);
    const State& s = *m_state;
    if (!s.postOpen || s.clock() - s.pendingSince >= m_limits.pendingMs)
        return false;
    return inForeground() && releasesSoFar() == s.pendingReleases;
}

std::vector<Result> Service::takeResults()
{
    std::vector<Result> results;
    std::lock_guard<std::mutex> hold(m_state->lock);
    results.swap(m_state->results);
    return results;
}

unsigned Service::post(const Post& post)
{
    unsigned request = submit(Call::Post, post);
    if (m_onActive)
        m_onActive();
    return request;
}

unsigned Service::open(const Extras& extras)
{
    Post post;
    post.extras = extras;
    unsigned request = submit(Call::Open, post);
    if (m_onActive)
        m_onActive();
    return request;
}

unsigned Service::submit(Call call, const Post& post)
{
    State& s = *m_state;
    {
        std::lock_guard<std::mutex> hold(s.lock);
        if (s.results.size() >= m_limits.maxWaiting)
            return 0;
    }
    unsigned request = ++m_requests;

    Refusal refusal = Refusal::None;
    unsigned retryMs = 0;
    std::string field;
    std::vector<uint16_t> units;
    if (call == Call::Post && (!utf8ToUtf16(post.text, units) || units.size() > m_limits.maxText))
        refusal = Refusal::Text;
    else if (call == Call::Post && (!utf8ToUtf16(post.topic, units) || units.size() > m_limits.maxTopic))
        refusal = Refusal::Topic;
    else if (call == Call::Post && (!utf8ToUtf16(post.searchKey, units) || units.size() > m_limits.maxSearchKey))
        refusal = Refusal::SearchKey;
    else
        refusal = checkExtras(post.extras, call, field, post.searchKey, post.text);
    if (refusal == Refusal::None && !m_config.usable())
        refusal = Refusal::Community;

    bool start = false;
    {
        std::lock_guard<std::mutex> hold(s.lock);
        // Asked for in the background or during the exit: nothing goes to the library.
        if (refusal == Refusal::None && (exiting() || s.stopping.load() || !inForeground())) {
            Result result;
            result.request = request;
            result.result = "cancelled";
            s.say(std::string(call == Call::Open ? "open" : "post") + " canceled, " + (exiting() ? "the app is exiting" : "the app isn't in the foreground"));
            s.results.push_back(std::move(result));
            return request;
        }
        if (refusal == Refusal::None && s.postOpen)
            refusal = Refusal::Busy;
        if (refusal == Refusal::None && call == Call::Post && s.hasLast) {
            uint64_t since = s.clock() - s.lastEnd;
            if (since < m_limits.gapMs) {
                refusal = Refusal::Gap;
                retryMs = static_cast<unsigned>(m_limits.gapMs - since);
            }
        }
        if (refusal == Refusal::None && !claim(&s))
            refusal = Refusal::Busy;
        if (refusal != Refusal::None) {
            Result result;
            result.request = request;
            result.result = "refused";
            result.reason = refusalName(refusal);
            result.retryMs = retryMs;
            result.field = field;
            s.say(std::string(call == Call::Open ? "open " : "") + "refused " + result.reason + (field.empty() ? "" : " " + field)
                + (retryMs ? ", " + std::to_string(retryMs) + " ms left" : ""));
            s.results.push_back(std::move(result));
            return request;
        }
        s.postOpen = true;
        s.havePending = true;
        s.pendingRequest = request;
        s.pendingCall = call;
        s.pendingReleases = releasesSoFar();
        s.pendingSince = s.clock();
        s.pending = post;
        start = !s.running;
        if (start)
            s.running = true;
    }
    if (start && !startThread()) {
        unclaim(&s);
        std::lock_guard<std::mutex> hold(s.lock);
        s.postOpen = false;
        s.havePending = false;
        Result result;
        result.request = request;
        result.result = "failed";
        result.reason = "thread";
        s.say("failed (thread)");
        s.results.push_back(std::move(result));
    }
    return request;
}

} // namespace Community

// Biscotti.h's, kept beside what it waits on.
bool stopCommunity(unsigned waitMs)
{
    return Community::drainWorkers(waitMs);
}

} // namespace Biscotti
