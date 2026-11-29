// The stream in HlsStream.h.

#include "HlsStream.h"

#include "Retry.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <iterator>
#include <limits>

namespace Media {

namespace {

// curl and OpenSSL's handshakes run on this thread.
constexpr size_t kStackSize = 512 * 1024;
// How much of a failed answer goes to the client, for an error code in it.
constexpr size_t kBodyKept = 4096;
constexpr int kLiveStartSegments = 3;
// A live start goes this many back when segments come at 1 / kQuickStartShare of the variant's
// bandwidth or faster.
constexpr int kQuickStartSegments = 2;
constexpr double kQuickStartShare = 0.5;
// While a live stream reconnects, the gap between polls doubles from kDeadPollGap up to this.
constexpr double kReconnectGapMost = 8;
// A live stream ends after this many polls running that failed, listed no segments or had ENDLIST,
// this far apart, and the master not answering once more after them.
constexpr int kDeadPolls = 3;
constexpr double kDeadPollGap = 2;
// A live reload that nothing answered or the server failed gets one more try before it counts.
constexpr int kReloadTries = 2;
// The most a live reload waits, so the connection to the playlist's host stays open.
constexpr double kWarmGap = 3;
// Anything else gets this many tries when nothing answers or the server fails. After that a VOD
// segment ends the stream and a live one gets skipped.
constexpr int kTries = 3;
constexpr int kNoVariantAsked = -2;
// The share of a segment's length the stream's own pick leaves for fetching one: for the variant
// playing or a lower one, and for a higher one, which it climbs to only with room to spare.
constexpr double kKeepShare = 0.85;
constexpr double kClimbShare = 0.7;
// How far a renumbered window's program dates may sit from the old ones and still be the same
// grid: an ad's 0.235 s closing segment moves it that much.
constexpr double kGridSlack = 0.5;
// How much of a segment its fingerprint reads. Each segment starts with its own timestamps.
constexpr size_t kPrintBytes = 64 * 1024;

// The first segment at or after time, less kGridSlack, when every segment has a program date and
// they run in order. segments.size() when there's none, or it starts more than kGridSlack late.
size_t follower(const std::vector<Hls::Segment>& segments, double time)
{
    if (time < 0)
        return segments.size();
    for (size_t index = 0; index < segments.size(); ++index) {
        double at = segments[index].programTime;
        if (at < 0 || (index && at <= segments[index - 1].programTime))
            return segments.size();
    }
    for (size_t index = 0; index < segments.size(); ++index) {
        double at = segments[index].programTime;
        if (at >= time - kGridSlack)
            return at - time <= kGridSlack ? index : segments.size();
    }
    return segments.size();
}

// A language tag's first part, lowercased: "pt" for "pt-BR".
std::string primaryLanguage(const std::string& tag)
{
    std::string out = tag.substr(0, tag.find_first_of("-_"));
    for (auto& letter : out)
        letter = static_cast<char>(tolower(static_cast<unsigned char>(letter)));
    return out;
}

// Why a playlist's segments can't play, empty when they can: a key method other than AES-128, a
// key format other than identity, or AES-128 with nothing to decrypt it.
std::string keyProblem(const Hls::MediaPlaylist& playlist, bool canDecrypt)
{
    for (auto& segment : playlist.segments) {
        for (auto* key : { &segment.key, &segment.initKey }) {
            if (key->method.empty())
                continue;
            if (key->method != "AES-128")
                return key->method + " segments can't be decrypted";
            if (!key->format.empty())
                return "keys in the " + key->format + " format can't be used";
            if (!canDecrypt)
                return "AES-128 segments with AES-128 off";
        }
    }
    return { };
}

// FNV-1a over a segment's size and its first kPrintBytes.
uint64_t fingerprint(const std::vector<uint8_t>& body)
{
    uint64_t hash = 14695981039346656037ull;
    auto mix = [&](uint8_t byte) {
        hash ^= byte;
        hash *= 1099511628211ull;
    };
    for (int shift = 0; shift < 64; shift += 8)
        mix(static_cast<uint8_t>(static_cast<uint64_t>(body.size()) >> shift));
    size_t read = std::min(body.size(), kPrintBytes);
    for (size_t index = 0; index < read; ++index)
        mix(body[index]);
    return hash;
}

// The most a fetch of each kind takes in and how long it takes in all, on top of the fetcher's stall
// limit. A segment's size is the most curl sets aside for a body, and its time is far past any a
// player waits for. A key is 16 bytes.
Limits limitsFor(HlsStream::Fetch what)
{
    switch (what) {
    case HlsStream::Fetch::Playlist:
    case HlsStream::Fetch::Init:
        return { 16 * 1024 * 1024, 60 };
    case HlsStream::Fetch::Segment:
        return { 64 * 1024 * 1024, 300 };
    case HlsStream::Fetch::Key:
        return { 1024, 30 };
    }
    return { };
}

std::string megabits(double bitsPerSecond)
{
    char text[32];
    snprintf(text, sizeof text, "%.1f Mbit/s", bitsPerSecond / 1e6);
    return text;
}

// What tells one init apart from another: its URI, its byte range and the key it's under, so the
// same file at another range or key gets fetched. Empty with no init.
std::string initIdentity(const Hls::Segment& segment)
{
    if (segment.init.empty())
        return { };
    const Hls::Key& key = segment.initKey;
    std::string identity = segment.init + '\n' + std::to_string(segment.initRange.offset) + '+'
        + std::to_string(segment.initRange.length) + '\n' + key.method + '\n' + key.uri + '\n' + key.format;
    if (key.hasIv)
        identity.append(reinterpret_cast<const char*>(key.iv), sizeof(key.iv));
    return identity;
}

} // namespace

HlsStream::HlsStream(Fetcher& fetcher, Client& client, double maxAhead, uint32_t maxHeight, int core, int priority)
    : m_fetcher(fetcher)
    , m_client(client)
    , m_maxAhead(maxAhead)
    , m_maxHeight(maxHeight)
    , m_core(core)
    , m_priority(priority)
{
}

HlsStream::~HlsStream()
{
    stop();
}

void HlsStream::setPlayable(std::function<bool(const Hls::Variant&)> playable)
{
    m_playable = std::move(playable);
}

void HlsStream::setDecodable(std::function<std::string(const Hls::Variant&)> decodable)
{
    m_decodable = std::move(decodable);
}

void HlsStream::refusePictures(uint32_t width, uint32_t height)
{
    uint64_t pixels = static_cast<uint64_t>(width) * height;
    uint64_t refused = m_refusedPixels.load();
    while (pixels && (!refused || pixels < refused) && !m_refusedPixels.compare_exchange_weak(refused, pixels)) { }
}

void HlsStream::setSeparateAudio(bool on)
{
    m_separateAudio = on;
}

void HlsStream::setMaxAheadBytes(uint64_t bytes)
{
    m_maxAheadBytes = bytes;
}

bool HlsStream::aheadFull()
{
    double ahead = m_client.ahead();
    if (ahead >= m_maxAhead)
        return true;
    return m_maxAheadBytes && ahead >= kBytesFloor && m_client.aheadBytes() >= m_maxAheadBytes;
}

void HlsStream::setAudioLanguage(const std::string& language)
{
    m_audioLanguage = language;
}

void HlsStream::setAudioPlayable(std::function<bool(const std::string&)> playable)
{
    m_audioPlayable = std::move(playable);
}

void HlsStream::setDecrypt(Decrypt decrypt)
{
    m_decrypt = std::move(decrypt);
}

void HlsStream::setReconnect(double seconds)
{
    m_reconnectFor = std::max(seconds, 0.0);
}

void HlsStream::setKeepAfterEnd(bool on)
{
    m_keepAfterEnd = on;
}

void HlsStream::setLiveStart(int segments, double rate)
{
    m_liveStartSetting = std::max(segments, 0);
    m_liveStartRate = rate;
}

int HlsStream::liveBack(const std::vector<Hls::Variant>& variants, std::string& why) const
{
    if (m_liveStartSetting > 0) {
        why = "as set";
        return m_liveStartSetting;
    }
    double rate = m_segments.known() ? m_segments.estimate() : m_liveStartRate;
    if (variants.empty()) {
        why = "a media playlist with no bandwidth to go by";
        return kLiveStartSegments;
    }
    double bandwidth = variants[m_variant].bandwidth;
    if (rate <= 0) {
        why = "no rate known yet";
        return kLiveStartSegments;
    }
    std::string rates = "segments came at " + megabits(rate) + " for " + megabits(bandwidth);
    if (bandwidth > rate * kQuickStartShare) {
        why = rates + ", under twice over";
        return kLiveStartSegments;
    }
    why = rates;
    return kQuickStartSegments;
}

HlsStream::AudioTracks HlsStream::audioTracks()
{
    std::lock_guard<std::mutex> locker(m_lock);
    return m_audioTracks;
}

std::vector<Hls::Rendition> HlsStream::renditions()
{
    std::lock_guard<std::mutex> locker(m_lock);
    return m_renditions;
}

void HlsStream::setAudioRendition(int index)
{
    std::lock_guard<std::mutex> locker(m_lock);
    auto& list = m_audioTracks.renditions;
    m_wantedAudio = index >= 0 && index < static_cast<int>(list.size()) ? list[index].name : std::string();
}

int HlsStream::chooseAudio(const std::vector<Hls::Rendition>& group, const std::string& wanted, const std::string& language)
{
    if (group.empty())
        return -1;
    for (size_t index = 0; !wanted.empty() && index < group.size(); ++index) {
        if (group[index].name == wanted)
            return static_cast<int>(index);
    }
    for (size_t index = 0; index < group.size(); ++index) {
        if (group[index].isDefault)
            return static_cast<int>(index);
    }
    std::string ours = primaryLanguage(language);
    for (size_t index = 0; !ours.empty() && index < group.size(); ++index) {
        if (primaryLanguage(group[index].language) == ours)
            return static_cast<int>(index);
    }
    return 0;
}

HlsStream::AudioTracks HlsStream::audioFor(const Hls::Variant& variant, const std::vector<Hls::Rendition>& all, const std::string& wanted) const
{
    AudioTracks tracks;
    if (variant.audioGroup.empty())
        return tracks;
    for (auto& rendition : all) {
        if (rendition.type == Hls::Rendition::Type::Audio && rendition.group == variant.audioGroup)
            tracks.renditions.push_back(rendition);
    }
    std::string group = "audio group \"" + variant.audioGroup + "\"";
    if (tracks.renditions.empty()) {
        tracks.reason = group + " lists no renditions, so the variant plays alone";
        return tracks;
    }
    tracks.chosen = chooseAudio(tracks.renditions, wanted, m_audioLanguage);
    auto& chosen = tracks.renditions[tracks.chosen];
    std::string what = "\"" + chosen.name + "\"";
    if (!chosen.language.empty())
        what += " (" + chosen.language + ")";
    if (chosen.channels)
        what += ", " + std::to_string(chosen.channels) + " ch";
    std::string count = std::to_string(tracks.renditions.size()) + " in " + group;
    if (!m_separateAudio) {
        tracks.reason = "separate audio off: " + count + " left alone, the variant plays alone";
        return tracks;
    }
    if (!variant.audioCodecs.empty() && m_audioPlayable) {
        bool playable = false;
        std::string codecs;
        for (auto& codec : variant.audioCodecs) {
            playable = playable || m_audioPlayable(codec);
            codecs += (codecs.empty() ? "" : ",") + codec;
        }
        if (!playable) {
            tracks.reason = group + " is " + codecs + ", which can't play, so the variant plays alone";
            return tracks;
        }
    }
    const char* why = "the first";
    if (!wanted.empty() && chosen.name == wanted)
        why = "asked for";
    else if (chosen.isDefault)
        why = "DEFAULT=YES";
    else if (!m_audioLanguage.empty() && primaryLanguage(chosen.language) == primaryLanguage(m_audioLanguage))
        why = "the console's language";
    tracks.separate = !chosen.uri.empty();
    tracks.reason = what + " of " + count + ", " + why + ", " + (tracks.separate ? "from its own playlist" : "in the variant's segments");
    return tracks;
}

bool HlsStream::start(const std::string& url, double startTime, int variant)
{
    stop();
    m_stop = false;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_wantedVariant = kNoVariantAsked;
        m_cancel = false;
        m_seekable = false;
        m_seekWaiting = false;
        m_seeks = 0;
        m_seekCut = false;
        m_audioAgain = false;
    }
    m_handedSeek = 0;
    if (url != m_refusedUrl) {
        m_refusedUrl = url;
        m_refusedPixels = 0;
    }
    m_picking = variant < 0;
    m_variant = std::max(variant, 0);
    m_edgeCushion = 0;
    for (auto& cached : m_keys)
        cached = KeyCache { };
    m_nextKey = 0;
    return m_thread.start(kStackSize, [this, url, startTime] { run(url, startTime); }, m_core, m_priority, "HLS stream");
}

void HlsStream::stop()
{
    m_stop = true;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_cancel = true;
        ++m_wakes;
        m_wake.notify_all();
    }
    m_thread.join();
}

unsigned HlsStream::seek(double startTime, int variant, bool audioAgain)
{
    static_assert(kKeepVariant == kNoVariantAsked, "a seek that keeps the variant asks for none");
    std::lock_guard<std::mutex> locker(m_lock);
    if (!m_seekable || m_stop)
        return 0;
    m_seekWaiting = true;
    m_seekTo = startTime;
    if (variant != kKeepVariant)
        m_wantedVariant = variant;
    m_audioAgain = m_audioAgain || audioAgain;
    m_seekCut = m_seekCut || m_fetching;
    m_cancel = true;
    ++m_wakes;
    m_wake.notify_all();
    return ++m_seeks;
}

bool HlsStream::seekWanted()
{
    std::lock_guard<std::mutex> locker(m_lock);
    return m_seekWaiting;
}

bool HlsStream::takeSeek(double& startTime, unsigned& number, bool& cut, int& variant, bool& audioAgain)
{
    std::lock_guard<std::mutex> locker(m_lock);
    if (!m_seekWaiting)
        return false;
    startTime = m_seekTo;
    number = m_seeks;
    cut = m_seekCut;
    variant = m_wantedVariant;
    audioAgain = m_audioAgain;
    m_seekWaiting = false;
    m_seekCut = false;
    m_wantedVariant = kNoVariantAsked;
    m_audioAgain = false;
    m_cancel = m_stop.load();
    return true;
}

bool HlsStream::finishing()
{
    std::lock_guard<std::mutex> locker(m_lock);
    if (m_seekWaiting)
        return false;
    if (!m_keepAfterEnd)
        m_seekable = false;
    return true;
}

bool HlsStream::waitForSeek()
{
    std::unique_lock<std::mutex> locker(m_lock);
    m_wake.wait(locker, [&] { return m_stop.load() || m_seekWaiting; });
    return !m_stop;
}

void HlsStream::seekAudio(AudioFeed& feed, double startTime)
{
    if (!feed.loaded || feed.live || !feed.playlist.ended)
        return;
    auto& segments = feed.playlist.segments;
    feed.next = 0;
    feed.position = 0;
    while (feed.next + 1 < segments.size() && feed.position + segments[feed.next].duration <= startTime)
        feed.position += segments[feed.next++].duration;
    feed.ended = false;
    feed.haveLast = false;
    feed.discontinuity = true;
    feed.initAgain = !feed.initBody.empty();
}

void HlsStream::setVariant(int variant)
{
    std::lock_guard<std::mutex> locker(m_lock);
    m_wantedVariant = variant;
    ++m_wakes;
    m_wake.notify_all();
}

int HlsStream::takeWantedVariant()
{
    std::lock_guard<std::mutex> locker(m_lock);
    int wanted = m_wantedVariant;
    m_wantedVariant = kNoVariantAsked;
    return wanted;
}

bool HlsStream::variantWanted()
{
    std::lock_guard<std::mutex> locker(m_lock);
    return m_wantedVariant != kNoVariantAsked;
}

size_t HlsStream::liveStart(const Hls::MediaPlaylist& playlist, bool useStart, int back)
{
    auto& segments = playlist.segments;
    if (useStart && !std::isnan(playlist.startOffset)) {
        double length = 0;
        for (auto& segment : segments)
            length += segment.duration;
        double at = playlist.startOffset < 0 ? std::max(length + playlist.startOffset, 0.0) : playlist.startOffset;
        size_t next = 0;
        double position = 0;
        while (next + 1 < segments.size() && position + segments[next].duration <= at)
            position += segments[next++].duration;
        return next;
    }
    size_t count = static_cast<size_t>(std::max(back, 1));
    size_t next = segments.size() > count ? segments.size() - count : 0;
    // An ad's first segment comes after a discontinuity, and a pod's next ad has a cue of its own.
    while (next > 0 && next < segments.size() && segments[next].ad && !segments[next].discontinuity
        && segments[next - 1].ad && segments[next - 1].cue == segments[next].cue)
        --next;
    return next;
}

const char* HlsStream::name(Fetch what)
{
    switch (what) {
    case Fetch::Playlist:
        return "playlist";
    case Fetch::Init:
        return "init";
    case Fetch::Segment:
        return "segment";
    case Fetch::Key:
        return "key";
    }
    return "request";
}

bool HlsStream::pause(double seconds)
{
    std::unique_lock<std::mutex> locker(m_lock);
    unsigned seen = m_wakes;
    m_wake.wait_for(locker, std::chrono::duration<double>(seconds), [&] { return m_cancel.load() || m_wakes != seen; });
    return !m_stop;
}

bool HlsStream::pauseFully(double seconds)
{
    auto until = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    std::unique_lock<std::mutex> locker(m_lock);
    m_wake.wait_until(locker, until, [&] { return m_stop.load() || m_wantedVariant != kNoVariantAsked; });
    return !m_stop;
}

bool HlsStream::fetch(const std::string& url, Response& response, bool report, int tries, Fetch what, uint64_t sequence,
    const Hls::ByteRange* range)
{
    bool linkChecked = false;
    for (int attempt = 1;; ++attempt) {
        m_fetching = true;
        Limits limits = limitsFor(what);
        response = range && range->length ? m_fetcher.getRangeLimited(url, range->offset, range->length, limits, m_cancel)
                                          : m_fetcher.getLimited(url, limits, m_cancel);
        m_fetching = false;
        failCutShort(response);
        if (m_cancel)
            return false;
        if (what == Fetch::Key) {
            // A key's bytes go nowhere but the decryption.
            Response bare = response;
            bare.body.clear();
            m_client.fetched(what, sequence, bare);
        } else
            m_client.fetched(what, sequence, response);
        if (response.ok())
            return true;
        // A 2xx cut short is the network's doing, so it gets tried again like no answer. One over a
        // size limit is the answer's own.
        if ((response.complete || response.overLimit) && !mayPass(response.status))
            break;
        double ahead = m_client.ahead();
        double wait = retryWait(attempt, tries, ahead);
        // Past the last try, one that nothing answered gets one more when the link was down and
        // came back.
        bool linkBack = false;
        if (wait < 0 && !response.status && !linkChecked) {
            linkChecked = true;
            linkBack = checkLink() == Link::Back;
            if (m_cancel)
                return false;
            if (linkBack)
                wait = 0;
        }
        if (wait < 0)
            break;
        m_client.retrying(what, attempt, wait, ahead, linkBack);
        if (wait > 0 && !pause(wait))
            return false;
    }
    if (what == Fetch::Key)
        response.body.clear();
    if (report)
        reportFailure(url, response);
    return false;
}

bool HlsStream::fetchMedia(const std::string& url, const Hls::ByteRange& range, const Hls::Key& key, uint64_t sequence,
    Response& response, bool report, int tries, Fetch what)
{
    if (!fetch(url, response, report, tries, what, sequence, &range))
        return false;
    if (key.method.empty())
        return true;
    std::string error;
    auto cached = std::find_if(std::begin(m_keys), std::end(m_keys), [&](const KeyCache& entry) { return entry.valid && entry.uri == key.uri; });
    if (cached == std::end(m_keys)) {
        Response answer;
        cached = &m_keys[m_nextKey];
        m_nextKey = (m_nextKey + 1) % std::size(m_keys);
        cached->valid = false;
        if (!fetch(key.uri, answer, report, tries, Fetch::Key, sequence))
            return false;
        if (answer.body.size() != sizeof(cached->bytes)) {
            error = "the key is " + std::to_string(answer.body.size()) + " bytes, not 16";
            std::fill(answer.body.begin(), answer.body.end(), 0);
            if (report)
                m_client.failed(answer.status, key.uri, "", error);
            response.error = error;
            return false;
        }
        std::copy(answer.body.begin(), answer.body.end(), cached->bytes);
        std::fill(answer.body.begin(), answer.body.end(), 0);
        cached->uri = key.uri;
        cached->valid = true;
    }
    // Without an IV the media sequence number is one, big-endian.
    uint8_t iv[16] = {};
    if (key.hasIv)
        std::copy(key.iv, key.iv + 16, iv);
    else {
        for (int index = 0; index < 8; ++index)
            iv[15 - index] = static_cast<uint8_t>(sequence >> (8 * index));
    }
    if (m_decrypt && m_decrypt(cached->bytes, iv, response.body, error))
        return true;
    response.error = "the segment didn't decrypt: " + (error.empty() ? std::string("no decryptor") : error);
    response.body.clear();
    if (report)
        m_client.failed(0, url, "", response.error);
    return false;
}

void HlsStream::reportFailure(const std::string& url, const Response& response)
{
    size_t kept = std::min(response.body.size(), kBodyKept);
    std::string body(response.body.begin(), response.body.begin() + kept);
    std::string message = response.error.empty() ? "HTTP " + std::to_string(response.status) : response.error;
    m_client.failed(response.status, url, body, message);
}

bool HlsStream::variantsOf(const std::string& text, const std::string& url, std::vector<Hls::Variant>& variants,
    std::string& error, std::string* summary, std::vector<Hls::Rendition>* renditions, std::string* detail) const
{
    if (!Hls::parseMaster(text, url, variants, error, renditions))
        return false;
    // Usher lists them in a different order each time it's asked.
    std::stable_sort(variants.begin(), variants.end(), [](const Hls::Variant& a, const Hls::Variant& b) {
        if (a.audioOnly != b.audioOnly)
            return b.audioOnly;
        if (a.bandwidth != b.bandwidth)
            return a.bandwidth > b.bandwidth;
        if (a.height != b.height)
            return a.height > b.height;
        return a.name < b.name;
    });
    std::string line = filter(variants, detail);
    if (summary)
        *summary = line;
    if (variants.empty()) {
        error = "the master lists no variant";
        return false;
    }
    return true;
}

int HlsStream::pick(const std::vector<Hls::Variant>& variants, int current) const
{
    int best = -1;
    int least = -1;
    uint64_t refused = m_refusedPixels.load();
    for (size_t index = 0; index < variants.size(); ++index) {
        auto& variant = variants[index];
        if (variant.audioOnly || !variant.height)
            continue;
        if (refused && static_cast<uint64_t>(variant.width) * variant.height >= refused)
            continue;
        // A portrait rendition is as tall as its long side until the connection is measured, so
        // the start is the same rung a landscape stream of that size would get, and then its short
        // side, so a tall one fits the same cap.
        bool tall = variant.width && variant.width < variant.height;
        uint32_t lines = tall && m_segments.known() ? variant.width : variant.height;
        if (lines > m_maxHeight)
            continue;
        if (least < 0 || variant.bandwidth < variants[least].bandwidth)
            least = static_cast<int>(index);
        bool climb = current >= 0 && current < static_cast<int>(variants.size())
            && variant.bandwidth > variants[current].bandwidth;
        if (m_segments.known() && !m_segments.carries(variant.bandwidth, climb ? kClimbShare : kKeepShare))
            continue;
        if (best < 0 || variant.bandwidth > variants[best].bandwidth)
            best = static_cast<int>(index);
    }
    // Nothing the connection carries: the one that needs the least.
    if (best < 0)
        best = least;
    // Nothing that short: the one with video that needs the least.
    for (size_t index = 0; least < 0 && index < variants.size(); ++index) {
        auto& variant = variants[index];
        if (variant.audioOnly)
            continue;
        if (best < 0 || variant.bandwidth < variants[best].bandwidth)
            best = static_cast<int>(index);
    }
    return best < 0 ? 0 : best;
}

namespace {

std::string describeVariant(const Hls::Variant& variant)
{
    char text[160];
    if (variant.audioOnly)
        snprintf(text, sizeof(text), "%s %.2f Mbit/s", variant.name.c_str(), variant.bandwidth / 1e6);
    else if (variant.frameRate > 0)
        snprintf(text, sizeof(text), "%s %ux%u %.0f fps %.2f Mbit/s", variant.name.c_str(), variant.width,
            variant.height, variant.frameRate, variant.bandwidth / 1e6);
    else
        snprintf(text, sizeof(text), "%s %ux%u no fps %.2f Mbit/s", variant.name.c_str(), variant.width,
            variant.height, variant.bandwidth / 1e6);
    return text;
}

} // namespace

std::string HlsStream::filter(std::vector<Hls::Variant>& variants, std::string* detail) const
{
    // Each variant left out by its index, with the reason.
    std::vector<std::pair<size_t, std::string>> leftOut;
    auto leave = [&](size_t index, const char* reason) {
        leftOut.emplace_back(index, describeVariant(variants[index]) + " (" + reason + ")");
    };
    size_t total = variants.size();
    unsigned hevc = 0;
    unsigned av1 = 0;
    unsigned vp9 = 0;
    unsigned otherCodec = 0;
    unsigned portrait = 0;
    unsigned tooFast = 0;
    unsigned tooBig = 0;
    unsigned audioCodec = 0;
    std::vector<bool> leftTooBig(variants.size());
    std::vector<Hls::Variant> kept;
    int cheapest = -1;
    bool video = false;
    // Portrait renditions go only when the stream has a landscape one to play instead.
    bool landscape = std::any_of(variants.begin(), variants.end(), [](const Hls::Variant& variant) {
        return !variant.audioOnly && variant.height && variant.width >= variant.height;
    });
    for (size_t index = 0; index < variants.size(); ++index) {
        auto& variant = variants[index];
        if (variant.audioOnly) {
            kept.push_back(variant);
            continue;
        }
        // A master without CODECS lists no codec, and its variants stay.
        auto& codec = variant.videoCodec;
        if (!codec.empty() && codec != "avc1") {
            if (codec == "hvc1" || codec == "hev1")
                ++hevc;
            else if (codec == "av01")
                ++av1;
            else if (codec == "vp09" || codec == "vp08")
                ++vp9;
            else
                ++otherCodec;
            leave(index, ("codec " + codec).c_str());
            continue;
        }
        if (cheapest < 0 || variant.bandwidth < variants[cheapest].bandwidth)
            cheapest = static_cast<int>(index);
        if (landscape && variant.height && variant.width < variant.height) {
            ++portrait;
            leave(index, "portrait");
            continue;
        }
        // Only with separate audio, so a master the stream played before plays the same.
        if (m_separateAudio && m_audioPlayable && !variant.audioCodecs.empty()
            && std::none_of(variant.audioCodecs.begin(), variant.audioCodecs.end(), m_audioPlayable)) {
            ++audioCodec;
            leave(index, "audio codec");
            continue;
        }
        if (m_decodable) {
            std::string over = m_decodable(variant);
            if (!over.empty()) {
                ++tooBig;
                leftTooBig[index] = true;
                leave(index, ("too big, " + over).c_str());
                continue;
            }
        }
        if (m_playable && !m_playable(variant)) {
            ++tooFast;
            leave(index, "too fast");
            continue;
        }
        kept.push_back(variant);
        video = true;
    }
    // A rendition the decoder can't take isn't kept even then, since its setup would only fail.
    bool fallback = !video && cheapest >= 0 && !leftTooBig[cheapest];
    if (fallback) {
        // It was counted as left out, and it isn't.
        auto& stays = variants[cheapest];
        if (landscape && stays.height && stays.width < stays.height)
            --portrait;
        else if (m_separateAudio && m_audioPlayable && !stays.audioCodecs.empty()
            && std::none_of(stays.audioCodecs.begin(), stays.audioCodecs.end(), m_audioPlayable))
            --audioCodec;
        else
            --tooFast;
        kept.insert(kept.begin(), stays);
    }
    size_t left = total - kept.size();
    std::string summary;
    if (!left)
        summary = std::to_string(total) + " variants, none left out";
    else {
        summary = std::to_string(left) + " of " + std::to_string(total) + " left out:";
        const char* separator = " ";
        auto count = [&](unsigned number, const char* reason) {
            if (!number)
                return;
            summary += separator + std::to_string(number) + " " + reason;
            separator = ", ";
        };
        count(hevc, "hevc");
        count(av1, "av1");
        count(vp9, "vp9");
        count(otherCodec, "other codec");
        count(portrait, "portrait");
        count(tooFast, "too fast");
        count(tooBig, "too big");
        count(audioCodec, "audio codec");
    }
    if (fallback)
        summary += "; nothing left with video, kept " + kept.front().name;
    if (detail) {
        std::string out;
        for (auto& left : leftOut) {
            if (fallback && left.first == static_cast<size_t>(cheapest))
                continue;
            out += (out.empty() ? "" : ", ") + left.second;
        }
        std::string listed;
        for (auto& variant : kept)
            listed += (listed.empty() ? "" : ", ") + describeVariant(variant);
        *detail = "master: listed " + (listed.empty() ? std::string("none") : listed) + "; left out "
            + (out.empty() ? std::string("none") : out);
        if (fallback)
            *detail += "; nothing else with video, kept " + kept.front().name + " anyway";
    }
    variants = std::move(kept);
    return summary;
}

bool HlsStream::loadAudio(AudioFeed& feed, double startTime, double mainTime, double fromEnd,
    const std::function<bool(Response&)>& askMaster)
{
    bool reload = feed.loaded;
    bool live = reload && feed.live;
    Response response;
    bool loaded = fetch(feed.url, response, reload && !live, live ? kReloadTries : kTries, Fetch::Playlist);
    if (m_stop)
        return false;
    Hls::MediaPlaylist playlist;
    std::string error;
    bool parsed = loaded && Hls::parseMedia(std::string(response.body.begin(), response.body.end()), answeredFrom(response, feed.url), playlist, error);
    if (parsed && !(error = keyProblem(playlist, static_cast<bool>(m_decrypt))).empty())
        parsed = false;
    auto& segments = playlist.segments;
    // Live: the segment at the variant's program date, or as far from the end as the variant's.
    auto liveAt = [&] {
        size_t at = mainTime >= 0 ? follower(segments, mainTime) : segments.size();
        if (at < segments.size())
            return at;
        double back = 0;
        at = segments.size();
        while (at > 0 && back < fromEnd - 0.01)
            back += segments[--at].duration;
        return at;
    };

    if (!reload) {
        if (!parsed) {
            // The variant plays with whatever audio its own segments have.
            std::string why = !loaded ? (response.error.empty() ? "HTTP " + std::to_string(response.status) : response.error) : error;
            AudioTracks tracks;
            {
                std::lock_guard<std::mutex> locker(m_lock);
                m_audioTracks.separate = false;
                m_audioTracks.reason = "the audio rendition's playlist didn't load (" + why + "), so the variant plays alone";
                tracks = m_audioTracks;
            }
            m_client.audioChanged(tracks);
            feed.url.clear();
            return true;
        }
        feed.loaded = true;
        feed.live = !playlist.ended && !playlist.event;
        feed.next = 0;
        if (feed.live)
            feed.next = liveAt();
        else {
            feed.position = 0;
            while (feed.next + 1 < segments.size() && feed.position + segments[feed.next].duration <= startTime)
                feed.position += segments[feed.next++].duration;
        }
        feed.playlist = std::move(playlist);
        return true;
    }

    if (feed.live) {
        if (!parsed || segments.empty() || playlist.ended) {
            auto keepGoing = [&] {
                if (parsed && !segments.empty())
                    feed.playlist = std::move(playlist);
                feed.next = 0;
                while (feed.next < feed.playlist.segments.size() && feed.playlist.segments[feed.next].sequence <= feed.last)
                    ++feed.next;
                return true;
            };
            if (++feed.deadPolls < kDeadPolls)
                return keepGoing();
            // Once more at the master before giving up, for an audio URL of its own, and each
            // round while reconnecting.
            Response master;
            bool asked = askMaster && (!feed.masterAsked || feed.reconnecting);
            if (asked) {
                feed.masterAsked = true;
                if (askMaster(master)) {
                    feed.deadPolls = 0;
                    return keepGoing();
                }
                if (m_stop)
                    return false;
            }
            bool unreachable = !loaded && mayPass(response.status) && (!asked || (!master.ok() && mayPass(master.status)));
            if (unreachable && m_reconnectFor > 0) {
                if (!feed.reconnecting) {
                    feed.reconnecting = true;
                    feed.reconnectStarted = std::chrono::steady_clock::now();
                }
                if (std::chrono::duration<double>(std::chrono::steady_clock::now() - feed.reconnectStarted).count() < m_reconnectFor)
                    return keepGoing();
            }
            // A live pair ends with either one.
            if (!loaded)
                reportFailure(feed.url, response);
            else if (!parsed)
                m_client.failed(response.status, feed.url, "", error);
            else
                m_client.ended();
            return false;
        }
        feed.deadPolls = 0;
        feed.masterAsked = false;
        feed.reconnecting = false;
    } else if (!parsed) {
        if (loaded)
            m_client.failed(response.status, feed.url, "", error);
        return false;
    }
    size_t next = 0;
    while (next < segments.size() && feed.haveLast && segments[next].sequence <= feed.last)
        ++next;
    // Fell behind the window: back in line with the variant.
    if (feed.live && feed.haveLast && next < segments.size() && segments[next].sequence != feed.last + 1) {
        next = liveAt();
        feed.discontinuity = true;
    }
    feed.next = next;
    feed.playlist = std::move(playlist);
    return true;
}

bool HlsStream::feedAudio(AudioFeed& feed, double until)
{
    Response response;
    while (!m_cancel && feed.loaded && !feed.ended && feed.position < until - 0.001) {
        auto& segments = feed.playlist.segments;
        if (feed.next >= segments.size()) {
            feed.ended = feed.playlist.ended && !feed.live;
            break;
        }
        auto segment = segments[feed.next];
        if (segment.gap) {
            m_client.gap(segment.sequence, segment.duration, true);
            feed.discontinuity = true;
            feed.position += segment.duration;
            feed.last = segment.sequence;
            feed.haveLast = true;
            ++feed.next;
            continue;
        }
        if (feed.initAgain && !segment.init.empty() && initIdentity(segment) == feed.init) {
            Chunk chunk;
            chunk.init = true;
            chunk.data = feed.initBody.data();
            chunk.size = feed.initBody.size();
            chunk.sequence = segment.sequence;
            chunk.start = feed.position;
            chunk.discontinuity = true;
            chunk.variant = m_variant;
            chunk.altAudio = true;
            chunk.discontinuitySequence = segment.discontinuitySequence;
            chunk.seek = m_handedSeek;
            if (!m_client.chunk(chunk))
                return false;
        }
        feed.initAgain = false;
        if (!segment.init.empty() && initIdentity(segment) != feed.init) {
            if (!fetchMedia(segment.init, segment.initRange, segment.initKey, segment.sequence, response, true, kTries, Fetch::Init))
                return cutForSeek();
            feed.init = initIdentity(segment);
            if (response.body != feed.initBody) {
                Chunk chunk;
                chunk.init = true;
                chunk.data = response.body.data();
                chunk.size = response.body.size();
                chunk.sequence = segment.sequence;
                chunk.start = feed.position;
                chunk.discontinuity = true;
                chunk.variant = m_variant;
                chunk.altAudio = true;
                chunk.discontinuitySequence = segment.discontinuitySequence;
                chunk.seek = m_handedSeek;
                if (!m_client.chunk(chunk))
                    return false;
                feed.initBody = response.body;
                feed.discontinuity = true;
            }
        }
        bool got = fetchMedia(segment.uri, segment.range, segment.key, segment.sequence, response, !feed.live, kTries, Fetch::Segment);
        if (m_cancel)
            return !m_stop;
        if (got) {
            Chunk chunk;
            chunk.data = response.body.data();
            chunk.size = response.body.size();
            chunk.sequence = segment.sequence;
            chunk.start = feed.position;
            chunk.discontinuity = feed.discontinuity || segment.discontinuity;
            chunk.variant = m_variant;
            chunk.programTime = segment.programTime;
            chunk.altAudio = true;
            chunk.discontinuitySequence = segment.discontinuitySequence;
            chunk.seek = m_handedSeek;
            if (!m_client.chunk(chunk))
                return false;
            feed.discontinuity = false;
        } else if (feed.live)
            feed.discontinuity = true;
        else
            return false;
        feed.position += segment.duration;
        feed.last = segment.sequence;
        feed.haveLast = true;
        ++feed.next;
    }
    return !m_stop;
}

void HlsStream::run(std::string url, double startTime)
{
    // However the thread ends, seek() turns the stream down from then on.
    struct Unseekable {
        HlsStream& stream;
        ~Unseekable()
        {
            std::lock_guard<std::mutex> locker(stream.m_lock);
            stream.m_seekable = false;
        }
    } unseekable { *this };
    Response response;
    if (!fetch(url, response, true, kTries, Fetch::Playlist))
        return;
    std::string text(response.body.begin(), response.body.end());
    std::string error;
    std::vector<Hls::Variant> variants;
    std::vector<Hls::Rendition> renditions;
    std::string mediaUrl = url;
    if (Hls::isMaster(text)) {
        std::string summary;
        std::string detail;
        bool listed = variantsOf(text, answeredFrom(response, url), variants, error, &summary, &renditions, &detail);
        if (!summary.empty())
            m_client.filtered(summary);
        if (!detail.empty())
            m_client.listed(detail);
        if (!listed) {
            m_client.failed(response.status, url, text.substr(0, kBodyKept), error);
            return;
        }
        if (m_picking || m_variant >= static_cast<int>(variants.size())) {
            m_picking = true;
            m_variant = pick(variants, -1);
        }
        {
            char why[120];
            if (m_picking && variants[m_variant].height > m_maxHeight)
                snprintf(why, sizeof(why), "the stream's pick, nothing up to %u lines, the lowest rate", m_maxHeight);
            else if (m_picking)
                snprintf(why, sizeof(why), "the stream's pick, the highest up to %u lines %s", m_maxHeight,
                    m_segments.known() ? "the connection carries" : "with no rate known yet");
            else
                snprintf(why, sizeof(why), "asked for");
            m_client.chose(variants[m_variant], why);
        }
        mediaUrl = variants[m_variant].uri;
    } else {
        m_variant = 0;
        m_picking = false;
    }
    m_client.variants(variants);
    std::string backWhy;
    int back = liveBack(variants, backWhy);

    AudioFeed audio;
    std::string wantedAudio;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_renditions = renditions;
        m_audioTracks = AudioTracks { };
        wantedAudio = m_wantedAudio;
    }
    // Where a feed that changed rendition partway picks up, in the old one's seconds; -1 at the start.
    double audioResume = -1;
    // The audio for the variant playing. The client hears about it at the start and when it
    // changes, and a new rendition URL starts the feed over from where the old one got to.
    auto chooseAudioFor = [&](bool first) {
        if (variants.empty())
            return;
        AudioTracks tracks = audioFor(variants[m_variant], renditions, wantedAudio);
        std::string next = tracks.separate ? tracks.renditions[tracks.chosen].uri : std::string();
        bool changed = next != audio.url;
        if (changed) {
            audioResume = audio.loaded ? audio.position : -1;
            double position = audio.position;
            audio = AudioFeed { };
            audio.url = next;
            audio.position = position;
        }
        {
            std::lock_guard<std::mutex> locker(m_lock);
            changed = changed || m_audioTracks.reason != tracks.reason;
            m_audioTracks = tracks;
        }
        if ((first && !tracks.renditions.empty()) || (!first && changed))
            m_client.audioChanged(tracks);
    };
    chooseAudioFor(true);

    // The master asked again gives new URLs to the variants it still lists, matched by
    // Hls::sameVariant. False when the one playing isn't among them.
    auto renew = [&](const Response& master) {
        std::string again(master.body.begin(), master.body.end());
        std::vector<Hls::Variant> fresh;
        std::vector<Hls::Rendition> freshRenditions;
        if (!Hls::isMaster(again) || !variantsOf(again, answeredFrom(master, url), fresh, error, nullptr, &freshRenditions))
            return false;
        // Renditions keep their place, matched by type, group and name. The audio feed goes on
        // from where it is on its rendition's new URL.
        bool audioRenewed = false;
        for (auto& rendition : renditions) {
            for (auto& other : freshRenditions) {
                if (other.type != rendition.type || other.group != rendition.group || other.name != rendition.name || other.uri.empty())
                    continue;
                if (!audioRenewed && !audio.url.empty() && rendition.uri == audio.url) {
                    audio.url = other.uri;
                    audioRenewed = true;
                }
                rendition.uri = other.uri;
                break;
            }
        }
        {
            std::lock_guard<std::mutex> locker(m_lock);
            m_renditions = renditions;
        }
        bool playing = false;
        for (size_t index = 0; index < variants.size(); ++index) {
            int same = Hls::sameVariant(variants[index], fresh);
            if (same < 0)
                continue;
            variants[index].uri = fresh[static_cast<size_t>(same)].uri;
            playing = playing || static_cast<int>(index) == m_variant;
        }
        return playing;
    };

    // The master asked again for the audio's playlist: true when its rendition got a new URL.
    auto renewAudio = [&](Response& master) {
        if (variants.empty() || !fetch(url, master, false, kReloadTries, Fetch::Playlist))
            return false;
        std::string before = audio.url;
        if (renew(master))
            mediaUrl = variants[m_variant].uri;
        return audio.url != before;
    };

    bool first = true;
    bool live = false;
    // The length the client last heard.
    double told = 0;
    bool haveLast = false;
    uint64_t last = 0;
    // The last init's URI, range and key, as initIdentity puts them.
    std::string init;
    // The last init's bytes, since a live playlist can list the same init under a new URL.
    std::vector<uint8_t> initBody;
    // A seek moved the stream: the init goes out again before the next segment.
    bool initAgain = false;
    // The last playlist that had ended, and its URL, which a seek goes on from without a fetch.
    Hls::MediaPlaylist kept;
    std::string keptUrl;
    bool discontinuity = true;
    // Where the next segment starts, in seconds from the playlist's first segment.
    double position = 0;
    // Live polls running that failed, listed no segments or had ENDLIST, and whether the master
    // has been asked again since a poll last brought a segment.
    int deadPolls = 0;
    bool masterAsked = false;
    // The last segment handed or skipped: its program date and length, and whether it was an ad's
    // and which cue that ad had.
    double lastTime = -1;
    double lastDuration = 0;
    bool lastAd = false;
    std::string lastCue;
    // The broadcast's numbers less the session's, from the last load with
    // EXT-X-TWITCH-LIVE-SEQUENCE.
    bool numbered = false;
    int64_t numbering = 0;
    // The last segment's fingerprint, and whether the next one handed is checked against it, after
    // a window mapped by program date, where the old segments come again under new numbers.
    uint64_t lastPrint = 0;
    bool checkRepeat = false;
    // After an ad, a live segment is next, so a variant asked for can land.
    bool liveNext = false;
    auto held = [&] { return lastAd && !liveNext; };
    // A live segment that nothing answered for, waiting for the next reload to try it once more.
    uint64_t heldSegment = std::numeric_limits<uint64_t>::max();
    // While polls get no answer: since when, and how many rounds of waiting so far.
    bool reconnecting = false;
    auto reconnectStarted = std::chrono::steady_clock::now();
    int reconnectRounds = 0;
    auto secondsSince = [](std::chrono::steady_clock::time_point then) {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - then).count();
    };
    auto switchWanted = [&] { return !held() && variantWanted(); };
    while (!m_stop) {
        double seekTo = 0;
        unsigned seekNumber = 0;
        bool seekCut = false;
        int wanted = kNoVariantAsked;
        bool audioAgain = false;
        bool seeking = takeSeek(seekTo, seekNumber, seekCut, wanted, audioAgain);
        if (seeking)
            m_handedSeek = seekNumber;
        else if (!held())
            wanted = takeWantedVariant();
        const Hls::Variant* movedOnto = nullptr;
        if (wanted != kNoVariantAsked && !variants.empty()) {
            int next = wanted < 0 ? pick(variants, m_variant) : std::min(wanted, static_cast<int>(variants.size()) - 1);
            m_picking = wanted < 0;
            if (next != m_variant) {
                m_variant = next;
                mediaUrl = variants[next].uri;
                init.clear();
                initBody.clear();
                discontinuity = true;
                if (wanted < 0 && m_segments.known())
                    m_client.picked(variants[next], m_segments.estimate());
                if (seeking)
                    movedOnto = &variants[next];
                if (!audioAgain)
                    chooseAudioFor(false);
            }
        }
        if (audioAgain) {
            {
                std::lock_guard<std::mutex> locker(m_lock);
                wantedAudio = m_wantedAudio;
            }
            chooseAudioFor(false);
        }

        auto loadStarted = std::chrono::steady_clock::now();
        bool reload = !first && live;
        Hls::MediaPlaylist playlist;
        bool loaded = true;
        bool fetched = false;
        if (seeking && keptUrl == mediaUrl)
            playlist = kept;
        else {
            fetched = true;
            loaded = fetch(mediaUrl, response, !reload, reload ? kReloadTries : kTries, Fetch::Playlist);
            if (!loaded && cutForSeek())
                continue;
            if (m_stop || (!loaded && !reload))
                return;
            if (loaded && !Hls::parseMedia(std::string(response.body.begin(), response.body.end()), answeredFrom(response, mediaUrl), playlist, error)) {
                m_client.failed(response.status, mediaUrl, "", error);
                return;
            }
            if (loaded && !(error = keyProblem(playlist, static_cast<bool>(m_decrypt))).empty()) {
                m_client.failed(response.status, mediaUrl, "", error);
                return;
            }
            if (loaded && !live && playlist.ended) {
                kept = playlist;
                keptUrl = mediaUrl;
            }
        }
        auto& segments = playlist.segments;
        if (reconnecting && loaded && !segments.empty() && !playlist.ended) {
            reconnecting = false;
            m_client.reconnecting(false, secondsSince(reconnectStarted));
        }

        double duration = 0;
        for (auto& segment : segments)
            duration += segment.duration;
        size_t next = 0;
        bool hasNumbering = loaded && playlist.liveSequence >= 0;
        int64_t offset = hasNumbering ? playlist.liveSequence - static_cast<int64_t>(playlist.liveSequenceAt) : 0;
        if (first) {
            live = !playlist.ended && !playlist.event;
            told = duration;
            m_client.playlist(live, duration);
            if (live) {
                next = liveStart(playlist, true, back);
                bool fromStart = !std::isnan(playlist.startOffset);
                m_client.liveStarted(fromStart ? -1 : back, fromStart ? "EXT-X-START" : backWhy);
            } else {
                while (next + 1 < segments.size() && position + segments[next].duration <= startTime)
                    position += segments[next++].duration;
            }
            first = false;
        } else if (seeking && !live) {
            position = 0;
            while (next + 1 < segments.size() && position + segments[next].duration <= seekTo)
                position += segments[next++].duration;
            discontinuity = true;
            haveLast = false;
            initAgain = !initBody.empty();
            seekAudio(audio, seekTo);
            // A rendition the seek changed to starts where the seek goes.
            if (!audio.url.empty() && !audio.loaded)
                audioResume = seekTo;
            if (next < segments.size())
                m_client.seeked(seekTo, segments[next].sequence, position, seekCut, movedOnto, fetched);
        } else {
            if (!live && duration > told) {
                told = duration;
                m_client.playlist(false, duration);
            }
            // The session's numbers gave way to the broadcast's, the same segments under new
            // numbers.
            if (live && haveLast && numbered && numbering && hasNumbering && !offset
                && (numbering > 0 || static_cast<uint64_t>(-numbering) <= last))
                last = static_cast<uint64_t>(static_cast<int64_t>(last) + numbering);
            while (next < segments.size() && segments[next].sequence <= last)
                ++next;
            // Numbered from further back than the window reaches, the way a stream that starts
            // over can be.
            if (live && haveLast && next == segments.size() && !segments.empty()
                && segments.back().sequence + segments.size() < last)
                next = 0;
            // Fell behind the window, or a variant numbers its segments differently, or the
            // session's numbers gave way with nothing to map them by but the dates.
            if (next < segments.size() && haveLast && segments[next].sequence != last + 1) {
                size_t same = live ? follower(segments, lastTime + lastDuration) : segments.size();
                if (same < segments.size()) {
                    next = same;
                    checkRepeat = true;
                } else {
                    discontinuity = true;
                    if (next == 0 && live)
                        next = liveStart(playlist, false, back);
                }
            }
        }
        if (hasNumbering) {
            numbered = true;
            numbering = offset;
        }
        // The audio's playlist, once or with each of the variant's loads while it can grow. A
        // live one keeps getting asked after ENDLIST, so its dead polls can end the pair.
        if (loaded && !audio.url.empty() && (!audio.loaded || audio.live || !audio.playlist.ended)) {
            double mainTime = next < segments.size() ? segments[next].programTime : -1;
            double fromEnd = 0;
            for (size_t index = next; index < segments.size(); ++index)
                fromEnd += segments[index].duration;
            double resume = audioResume >= 0 ? audioResume : startTime;
            bool fresh = !audio.loaded;
            if (!loadAudio(audio, resume, mainTime, fromEnd, renewAudio))
                return;
            if (fresh && audio.loaded && audioResume >= 0)
                audio.discontinuity = true;
            audioResume = -1;
        }
        if (loaded && !live && playlist.ended) {
            std::lock_guard<std::mutex> locker(m_lock);
            m_seekable = true;
        }
        // What a fresh start three back holds, going by the longest of the newest three so an ad's
        // 0.235 s closing segment doesn't count for one. Three even after a start two back, so a
        // stall at the edge leaves the stream at the safer depth.
        double cushion = 0;
        if (live) {
            for (size_t index = segments.size() > kLiveStartSegments ? segments.size() - kLiveStartSegments : 0;
                index < segments.size(); ++index)
                cushion = std::max(cushion, kLiveStartSegments * segments[index].duration);
        }

        size_t handed = 0;
        bool switched = false;
        for (; next < segments.size() && !m_stop; ++next) {
            auto& segment = segments[next];
            m_edgeCushion = next + 1 >= segments.size() ? static_cast<float>(cushion) : 0.0f;
            liveNext = lastAd && !segment.ad;
            if (switchWanted() || seekWanted())
                break;
            while (aheadFull() && !switchWanted() && !seekWanted()) {
                if (!pause(0.25))
                    return;
            }
            if (switchWanted() || seekWanted())
                break;
            if (segment.gap) {
                m_client.gap(segment.sequence, segment.duration, false);
                discontinuity = true;
                position += segment.duration;
                last = segment.sequence;
                haveLast = true;
                lastTime = segment.programTime;
                lastDuration = segment.duration;
                ++handed;
                if (!audio.url.empty() && !feedAudio(audio, position))
                    return;
                continue;
            }
            if (initAgain && !segment.init.empty() && initIdentity(segment) == init) {
                Chunk chunk;
                chunk.init = true;
                chunk.data = initBody.data();
                chunk.size = initBody.size();
                chunk.sequence = segment.sequence;
                chunk.start = position;
                chunk.discontinuity = true;
                chunk.variant = m_variant;
                chunk.discontinuitySequence = segment.discontinuitySequence;
                chunk.seek = m_handedSeek;
                if (!m_client.chunk(chunk))
                    return;
            }
            initAgain = false;
            if (!segment.init.empty() && initIdentity(segment) != init) {
                if (!fetchMedia(segment.init, segment.initRange, segment.initKey, segment.sequence, response, true, kTries, Fetch::Init)) {
                    if (cutForSeek())
                        break;
                    return;
                }
                init = initIdentity(segment);
                if (response.body != initBody) {
                    Chunk chunk;
                    chunk.init = true;
                    chunk.data = response.body.data();
                    chunk.size = response.body.size();
                    chunk.sequence = segment.sequence;
                    chunk.start = position;
                    chunk.discontinuity = true;
                    chunk.variant = m_variant;
                    chunk.discontinuitySequence = segment.discontinuitySequence;
                    chunk.seek = m_handedSeek;
                    if (!m_client.chunk(chunk))
                        return;
                    initBody = response.body;
                    discontinuity = true;
                }
            }
            bool got = fetchMedia(segment.uri, segment.range, segment.key, segment.sequence, response, !live, kTries, Fetch::Segment);
            if (m_stop)
                return;
            if (cutForSeek())
                break;
            std::string cue = segment.cue >= 0 ? playlist.cues[segment.cue].id : std::string();
            // A pod's next ad can list segments before its cue comes, so only two cues that differ
            // make a new ad without a discontinuity.
            bool adStart = segment.ad
                && (discontinuity || segment.discontinuity || !lastAd || (!cue.empty() && !lastCue.empty() && cue != lastCue));
            if (got) {
                m_segments.add(response, segment.duration);
                m_throughput = static_cast<uint32_t>(std::min(m_segments.estimate(), 4e9));
                uint64_t print = live ? fingerprint(response.body) : 0;
                bool repeat = checkRepeat && print == lastPrint;
                checkRepeat = false;
                lastPrint = print;
                Chunk chunk;
                chunk.data = response.body.data();
                chunk.size = response.body.size();
                chunk.sequence = segment.sequence;
                chunk.start = position;
                chunk.discontinuity = discontinuity || segment.discontinuity;
                chunk.variant = m_variant;
                chunk.ad = segment.ad;
                chunk.adStart = adStart;
                if (segment.ad && segment.cue >= 0)
                    chunk.cue = playlist.cues[segment.cue];
                chunk.programTime = segment.programTime;
                chunk.discontinuitySequence = segment.discontinuitySequence;
                chunk.seek = m_handedSeek;
                // A repeat is the segment handed last under its new number, and doesn't go out.
                if (!repeat) {
                    if (!m_client.chunk(chunk))
                        return;
                    discontinuity = false;
                    position += segment.duration;
                }
            } else if (live && mayPass(response.status) && segment.sequence != heldSegment) {
                // The reload says whether the connection is still there, and brings it again.
                heldSegment = segment.sequence;
                break;
            } else if (live) {
                discontinuity = true;
                position += segment.duration;
            } else
                return;
            last = segment.sequence;
            haveLast = true;
            lastTime = segment.programTime;
            lastDuration = segment.duration;
            if (adStart || !cue.empty() || !segment.ad)
                lastCue = cue;
            lastAd = segment.ad;
            liveNext = false;
            ++handed;
            if (!audio.url.empty() && !feedAudio(audio, position))
                return;

            // The stream's own pick follows the connection, from the next segment on, which the
            // new variant's playlist gives. It waits while an ad is playing or next.
            bool adNear = segment.ad || (next + 1 < segments.size() && segments[next + 1].ad);
            if (m_picking && !variants.empty() && !adNear) {
                int better = pick(variants, m_variant);
                if (better != m_variant) {
                    m_variant = better;
                    mediaUrl = variants[better].uri;
                    init.clear();
                    initBody.clear();
                    discontinuity = true;
                    m_client.picked(variants[better], m_segments.estimate());
                    chooseAudioFor(false);
                    switched = true;
                    break;
                }
            }
        }
        if (seekWanted())
            continue;
        // A reload that didn't come leaves the stream where it was.
        if (loaded)
            m_edgeCushion = next >= segments.size() ? static_cast<float>(cushion) : 0.0f;

        if (!live) {
            if (playlist.ended) {
                if (!switchWanted() && haveLast && !segments.empty() && last >= segments.back().sequence) {
                    if (!audio.url.empty() && !feedAudio(audio, std::numeric_limits<double>::infinity()))
                        return;
                    if (!finishing())
                        continue;
                    m_client.ended();
                    if (!m_keepAfterEnd || !waitForSeek())
                        return;
                    continue;
                }
                continue;
            }
        } else if (loaded && !segments.empty() && !playlist.ended) {
            deadPolls = 0;
            if (handed)
                masterAsked = false;
        } else if (++deadPolls >= kDeadPolls) {
            // Once more at the master before giving up, for variant URLs of its own, and each round
            // while reconnecting.
            Response master;
            bool asked = (!masterAsked || reconnecting) && !variants.empty();
            if (asked) {
                masterAsked = true;
                if (fetch(url, master, false, kReloadTries, Fetch::Playlist) && renew(master)) {
                    mediaUrl = variants[m_variant].uri;
                    deadPolls = 0;
                    continue;
                }
                if (m_stop)
                    return;
            }
            // Nothing says the stream is over: no answer, or a server error, from both.
            bool unreachable = !loaded && mayPass(response.status) && (!asked || (!master.ok() && mayPass(master.status)));
            if (unreachable && m_reconnectFor > 0) {
                if (!reconnecting) {
                    reconnecting = true;
                    reconnectStarted = std::chrono::steady_clock::now();
                    reconnectRounds = 0;
                    m_client.reconnecting(true, 0);
                }
                double spent = secondsSince(reconnectStarted);
                if (spent < m_reconnectFor) {
                    double gap = std::min(kDeadPollGap * (1 << std::min(reconnectRounds, 4)), kReconnectGapMost);
                    ++reconnectRounds;
                    if (!pauseFully(std::min(gap, m_reconnectFor - spent)))
                        return;
                    continue;
                }
            }
            if (asked && !master.ok())
                reportFailure(url, master);
            else if (!loaded)
                reportFailure(mediaUrl, response);
            else
                m_client.ended();
            return;
        }
        // Reloaded about as often as segments come, and twice as often when nothing new came,
        // counting from when the last load started, so fetches that took that long already wait
        // no more. A live stream's reloads keep its connection open, and one that looks to have
        // ended gets polled at a steady pace.
        double interval = segments.empty() ? playlist.targetDuration : segments.back().duration;
        if (!handed)
            interval /= 2;
        interval = std::clamp(interval, 0.5, std::max(playlist.targetDuration, 0.5));
        if (live)
            interval = deadPolls ? kDeadPollGap : std::min(interval, kWarmGap);
        interval -= std::chrono::duration<double>(std::chrono::steady_clock::now() - loadStarted).count();
        if (!switched && !switchWanted() && interval > 0 && !pause(interval))
            return;
    }
}

} // namespace Media
