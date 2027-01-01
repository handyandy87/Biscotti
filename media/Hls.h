// HLS playlists as the player needs them: a master's variants and renditions, and a media
// playlist's segments with the init segment, key and discontinuities that go with each, plus the
// few tags Twitch marks its stitched ads with. Everything else in a playlist gets skipped. URIs come
// back absolute.
//
// Internal.

#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace Media::Hls {

struct Variant {
    std::string uri;
    // The NAME of its video group when there is one, else the group's id.
    std::string name;
    uint32_t bandwidth { 0 };
    uint32_t width { 0 };
    uint32_t height { 0 };
    double frameRate { 0 };
    // The first video codec in CODECS by its four letters ("avc1", "hvc1", "av01"), empty when the
    // master lists none.
    std::string videoCodec;
    // No resolution and no video codec listed.
    bool audioOnly { false };
    // The entries of CODECS that are audio codecs ("mp4a.40.2", "ac-3"), as written.
    std::vector<std::string> audioCodecs;
    // The GROUP-IDs its AUDIO, SUBTITLES and CLOSED-CAPTIONS attributes name, empty for none.
    std::string audioGroup;
    std::string subtitlesGroup;
    std::string captionsGroup;
};

// An EXT-X-MEDIA entry.
struct Rendition {
    enum class Type { Audio, Video, Subtitles, ClosedCaptions };
    Type type { Type::Audio };
    std::string group;
    std::string name;
    // LANGUAGE as written ("en", "pt-BR"), empty when it has none.
    std::string language;
    bool isDefault { false };
    bool autoselect { false };
    bool forced { false };
    // The first number of CHANNELS, 0 when it has none.
    uint32_t channels { 0 };
    // Its own media playlist, empty when its media is in the variant's segments.
    std::string uri;
    // INSTREAM-ID, for closed captions ("CC1").
    std::string instreamId;
};

// The EXT-X-KEY a segment is under. NONE leaves method empty.
struct Key {
    // AES-128, SAMPLE-AES or whatever else the tag says.
    std::string method;
    std::string uri;
    // The IV when the tag gives one, else the segment's sequence number is.
    bool hasIv { false };
    uint8_t iv[16] {};
    // KEYFORMAT, empty for "identity".
    std::string format;
};

// A segment's EXT-X-BYTERANGE, or an EXT-X-MAP's BYTERANGE: length bytes from offset. A length of 0
// is the whole resource.
struct ByteRange {
    uint64_t offset { 0 };
    uint64_t length { 0 };
};

struct Segment {
    uint64_t sequence { 0 };
    std::string uri;
    ByteRange range;
    // The init segment it needs, empty when the playlist has none, its byte range, and the key it's
    // under: the one in effect where its EXT-X-MAP came.
    std::string init;
    ByteRange initRange;
    Key initKey;
    double duration { 0 };
    // Its times don't follow on from the segment before it.
    bool discontinuity { false };
    // EXT-X-DISCONTINUITY-SEQUENCE plus the discontinuities before it: the same number in every
    // rendition for the same stretch of media.
    uint64_t discontinuitySequence { 0 };
    Key key;
    // A stitched ad: its EXTINF title isn't empty or "live", or it has no title and starts inside
    // an ad's cue.
    bool ad { false };
    // Its EXT-X-PROGRAM-DATE-TIME in Unix seconds, -1 when it has none.
    double programTime { -1 };
    // The playlist's cue it starts inside, -1 when none or when it's titled live.
    int cue { -1 };
    // EXT-X-GAP: the server has no media for it, so it gets skipped, not fetched.
    bool gap { false };
};

// A twitch-stitched-ad DATERANGE, one per ad. Only these fields get read, so the tracking URLs,
// credentials and session ids next to them never get kept.
struct AdCue {
    std::string id;
    // Unix seconds.
    double start { 0 };
    double duration { 0 };
    // PREROLL, MIDROLL or POSTROLL.
    std::string rollType;
    // From 0.
    int podPosition { 0 };
    int podLength { 0 };
    std::string creative;
};

struct MediaPlaylist {
    uint64_t firstSequence { 0 };
    double targetDuration { 0 };
    // EXT-X-ENDLIST: nothing more will come, the way a finished VOD ends.
    bool ended { false };
    // EXT-X-PLAYLIST-TYPE:EVENT: segments only ever get added, so it can be played from anywhere
    // while it grows, the way the VOD of a broadcast that's still going does.
    bool event { false };
    // EXT-X-I-FRAMES-ONLY: each segment is one keyframe, for trick play, not for playing.
    bool iFramesOnly { false };
    // EXT-X-START's TIME-OFFSET, from the front when positive and from the end when negative. NaN
    // when there's none.
    double startOffset { std::numeric_limits<double>::quiet_NaN() };
    // The last EXT-X-TWITCH-LIVE-SEQUENCE: the broadcast's own number for the first live segment
    // after an ad, while the playlist counts from the viewer's session. -1 when there's none.
    int64_t liveSequence { -1 };
    // The sequence of the segment that tag goes in front of, or the next one when none follows it.
    uint64_t liveSequenceAt { 0 };
    std::vector<Segment> segments;
    std::vector<AdCue> cues;
};

// Whether a URL's path ends in .m3u8, in any case. Its query and fragment don't count.
inline bool isHlsUrl(const std::string& url)
{
    std::string path = url.substr(0, url.find_first_of("?#"));
    const std::string extension = ".m3u8";
    if (path.size() < extension.size())
        return false;
    return std::equal(extension.begin(), extension.end(), path.end() - extension.size(), [](char a, char b) {
        return a == std::tolower(static_cast<unsigned char>(b));
    });
}

bool isMaster(const std::string& text);
// renditions, when given, gets every EXT-X-MEDIA in the master's order.
bool parseMaster(const std::string& text, const std::string& url, std::vector<Variant>&, std::string& error,
    std::vector<Rendition>* renditions = nullptr);
bool parseMedia(const std::string& text, const std::string& url, MediaPlaylist&, std::string& error);
// The index in fresh of the variant that is old in a master asked for again: the one with its name
// when only one has it, else the one with its name, bandwidth, size, frame rate, video codec and
// audio group. -1 when none or more than one match.
int sameVariant(const Variant& old, const std::vector<Variant>& fresh);

// An ISO 8601 date and time ("2026-09-29T16:23:10.638Z", or with an offset like "+02:00") as Unix
// seconds, -1 when it isn't one.
double parseDate(const std::string&);

// reference resolved against the URL of the playlist it came from. Empty for an absolute URL that isn't
// http or https, unless the playlist itself is a file:// one.
std::string resolve(const std::string& base, const std::string& reference);

} // namespace Media::Hls
