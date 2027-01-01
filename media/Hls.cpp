// The parsing in Hls.h.

#include "Hls.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <strings.h>
#include <utility>

namespace Media::Hls {

namespace {

std::vector<std::string> lines(const std::string& text)
{
    std::vector<std::string> out;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos)
            end = text.size();
        std::string line = text.substr(start, end - start);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t'))
            line.pop_back();
        size_t lead = line.find_first_not_of(" \t");
        out.push_back(lead == std::string::npos ? std::string() : line.substr(lead));
        start = end + 1;
    }
    return out;
}

bool startsWith(const std::string& text, const char* prefix)
{
    return !text.compare(0, std::char_traits<char>::length(prefix), prefix);
}

bool readDuration(const char* text, double& seconds)
{
    char* end;
    double value = strtod(text, &end);
    if (end == text || !std::isfinite(value) || value < 0)
        return false;
    seconds = value;
    return true;
}

// NAME=value,NAME="value, with commas" into a map, quotes taken off. Anything that doesn't start
// with a name of letters, digits and dashes and an '=' gets skipped up to the next comma, so a
// broken value costs only itself and the attributes after it still come out.
std::map<std::string, std::string> attributes(const std::string& list)
{
    std::map<std::string, std::string> out;
    size_t at = 0;
    while (at < list.size()) {
        while (at < list.size() && list[at] == ' ')
            ++at;
        size_t equals = at;
        while (equals < list.size() && (isalnum(static_cast<unsigned char>(list[equals])) || list[equals] == '-'))
            ++equals;
        if (equals == at || equals >= list.size() || list[equals] != '=') {
            size_t next = list.find(',', equals);
            if (next == std::string::npos)
                break;
            at = next + 1;
            continue;
        }
        std::string name = list.substr(at, equals - at);
        std::string value;
        size_t next;
        if (equals + 1 < list.size() && list[equals + 1] == '"') {
            size_t close = list.find('"', equals + 2);
            if (close == std::string::npos)
                close = list.size();
            value = list.substr(equals + 2, close - equals - 2);
            next = list.find(',', close);
        } else {
            next = list.find(',', equals + 1);
            value = list.substr(equals + 1, (next == std::string::npos ? list.size() : next) - equals - 1);
        }
        out.emplace(name, value);
        if (next == std::string::npos)
            break;
        at = next + 1;
    }
    return out;
}

std::string attribute(const std::map<std::string, std::string>& list, const char* name)
{
    auto found = list.find(name);
    return found == list.end() ? std::string() : found->second;
}

} // namespace

// Whether text starts with a URL scheme and "://", so a relative reference with a URL in its query
// ("seg.ts?src=https://...") isn't taken for one.
static bool hasScheme(const std::string& text)
{
    size_t colon = text.find("://");
    if (colon == std::string::npos || !colon || !isalpha(static_cast<unsigned char>(text[0])))
        return false;
    for (size_t at = 1; at < colon; ++at) {
        if (!isalnum(static_cast<unsigned char>(text[at])) && text[at] != '+' && text[at] != '-' && text[at] != '.')
            return false;
    }
    return true;
}

// Whether text starts with prefix, which is in lower case, in any case.
static bool hasPrefix(const std::string& text, const char* prefix)
{
    return !strncasecmp(text.c_str(), prefix, strlen(prefix));
}

std::string resolve(const std::string& base, const std::string& reference)
{
    if (hasScheme(reference)) {
        // These fetches don't go through WebCore's own checks, and curl reads file:// URLs, so only a
        // playlist off the card can name another file there.
        bool allowed = hasPrefix(reference, "http://") || hasPrefix(reference, "https://") || hasPrefix(base, "file://");
        return allowed ? reference : std::string();
    }
    size_t scheme = base.find("://");
    if (scheme == std::string::npos)
        return reference;
    size_t pathStart = base.find_first_of("/?#", scheme + 3);
    std::string origin = base.substr(0, pathStart == std::string::npos ? base.size() : pathStart);
    if (startsWith(reference, "//"))
        return base.substr(0, scheme + 1) + reference;
    if (startsWith(reference, "/"))
        return origin + reference;
    // Relative to the base's folder, without its query.
    std::string path = base.substr(0, base.find_first_of("?#"));
    size_t slash = path.rfind('/');
    if (slash == std::string::npos || slash < scheme + 3)
        return origin + "/" + reference;
    return path.substr(0, slash + 1) + reference;
}

namespace {

bool isAudioCodec(const std::string& entry)
{
    static const char* const audio[] = { "mp4a", "ac-3", "ec-3", "opus", "flac", "mp3" };
    bool isAudio = false;
    for (auto prefix : audio)
        isAudio |= startsWith(entry, prefix);
    return isAudio;
}

// A CODECS list's entries, spaces taken off.
std::vector<std::string> codecList(const std::string& codecs)
{
    std::vector<std::string> out;
    size_t start = 0;
    while (start < codecs.size()) {
        size_t end = codecs.find(',', start);
        if (end == std::string::npos)
            end = codecs.size();
        std::string entry = codecs.substr(start, end - start);
        entry.erase(0, entry.find_first_not_of(' '));
        entry.erase(entry.find_last_not_of(' ') + 1);
        if (!entry.empty())
            out.push_back(entry);
        start = end + 1;
    }
    return out;
}

// The first entry of a CODECS list that isn't an audio codec, cut to its four letters.
std::string videoCodec(const std::string& codecs)
{
    for (auto& entry : codecList(codecs)) {
        if (!isAudioCodec(entry))
            return entry.substr(0, 4);
    }
    return { };
}

// A hex attribute ("0x1A2B...") as up to 16 bytes, right-aligned the way RFC 8216 pads an IV.
bool hexBytes(const std::string& text, uint8_t (&out)[16])
{
    if (text.size() < 3 || text[0] != '0' || (text[1] != 'x' && text[1] != 'X'))
        return false;
    std::string digits = text.substr(2);
    if (digits.size() > 32)
        return false;
    if (digits.size() % 2)
        digits.insert(0, "0");
    uint8_t bytes[16] = {};
    size_t at = 16 - digits.size() / 2;
    for (size_t index = 0; index < digits.size(); index += 2) {
        unsigned value;
        if (!isxdigit(static_cast<unsigned char>(digits[index])) || !isxdigit(static_cast<unsigned char>(digits[index + 1]))
            || sscanf(digits.c_str() + index, "%2x", &value) != 1)
            return false;
        bytes[at++] = static_cast<uint8_t>(value);
    }
    std::copy(bytes, bytes + 16, out);
    return true;
}

// "<length>[@<offset>]". Without an offset the range follows on from previous, the last range of
// the same resource.
// Both numbers are plain digits after any spaces or tabs, and the range has to end inside 64 bits.
bool byteRange(const std::string& text, const ByteRange* previous, ByteRange& range)
{
    auto blanks = [](const char* at) {
        while (*at == ' ' || *at == '\t')
            ++at;
        return at;
    };
    char* end = nullptr;
    const char* length = blanks(text.c_str());
    if (!isdigit(static_cast<unsigned char>(*length)))
        return false;
    errno = 0;
    range.length = strtoull(length, &end, 10);
    if (errno == ERANGE || !range.length)
        return false;
    if (*end == '@') {
        const char* offset = blanks(end + 1);
        if (!isdigit(static_cast<unsigned char>(*offset)))
            return false;
        range.offset = strtoull(offset, &end, 10);
        return errno != ERANGE && range.length <= std::numeric_limits<uint64_t>::max() - range.offset;
    }
    if (!previous || previous->length > std::numeric_limits<uint64_t>::max() - previous->offset)
        return false;
    range.offset = previous->offset + previous->length;
    return range.length <= std::numeric_limits<uint64_t>::max() - range.offset;
}

} // namespace

double parseDate(const std::string& text)
{
    int year, month, day, hour, minute, second, used = 0;
    if (sscanf(text.c_str(), "%4d-%2d-%2dT%2d:%2d:%2d%n", &year, &month, &day, &hour, &minute, &second, &used) != 6 || !used)
        return -1;
    double fraction = 0;
    size_t at = used;
    if (at < text.size() && text[at] == '.') {
        double scale = 0.1;
        for (++at; at < text.size() && isdigit(static_cast<unsigned char>(text[at])); ++at, scale /= 10)
            fraction += (text[at] - '0') * scale;
    }
    // Z, or an offset from UTC as +hh:mm, +hhmm or +hh.
    int offset = 0;
    if (at + 1 == text.size() && text[at] == 'Z')
        ++at;
    else if (at < text.size() && (text[at] == '+' || text[at] == '-')) {
        auto digits = [&](size_t from) {
            return from + 1 < text.size() && isdigit(static_cast<unsigned char>(text[from]))
                && isdigit(static_cast<unsigned char>(text[from + 1]));
        };
        int sign = text[at] == '-' ? -1 : 1;
        size_t from = at + 1;
        if (!digits(from))
            return -1;
        int hours = (text[from] - '0') * 10 + text[from + 1] - '0';
        int minutes = 0;
        from += 2;
        if (from < text.size() && text[from] == ':')
            ++from;
        if (digits(from)) {
            minutes = (text[from] - '0') * 10 + text[from + 1] - '0';
            from += 2;
        }
        if (hours > 23 || minutes > 59)
            return -1;
        offset = sign * (hours * 3600 + minutes * 60);
        at = from;
    }
    if (at != text.size() || month < 1 || month > 12 || day < 1 || day > 31)
        return -1;
    // Days since 1970-01-01 in the proleptic Gregorian calendar, with March as the first month.
    int shifted = month <= 2 ? year - 1 : year;
    int era = (shifted >= 0 ? shifted : shifted - 399) / 400;
    int yearOfEra = shifted - era * 400;
    int dayOfYear = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    int dayOfEra = yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear;
    double days = era * 146097.0 + dayOfEra - 719468;
    return days * 86400 + hour * 3600 + minute * 60 + second + fraction - offset;
}

bool isMaster(const std::string& text)
{
    return text.find("#EXT-X-STREAM-INF") != std::string::npos;
}

bool parseMaster(const std::string& text, const std::string& url, std::vector<Variant>& variants, std::string& error,
    std::vector<Rendition>* renditions)
{
    auto all = lines(text);
    if (all.empty() || !startsWith(all[0], "#EXTM3U")) {
        error = "not an HLS playlist";
        return false;
    }
    std::map<std::string, std::string> videoNames;
    if (renditions)
        renditions->clear();
    for (auto& line : all) {
        if (!startsWith(line, "#EXT-X-MEDIA:"))
            continue;
        auto list = attributes(line.substr(13));
        auto type = attribute(list, "TYPE");
        if (type == "VIDEO")
            videoNames[attribute(list, "GROUP-ID")] = attribute(list, "NAME");
        if (!renditions)
            continue;
        Rendition rendition;
        if (type == "AUDIO")
            rendition.type = Rendition::Type::Audio;
        else if (type == "VIDEO")
            rendition.type = Rendition::Type::Video;
        else if (type == "SUBTITLES")
            rendition.type = Rendition::Type::Subtitles;
        else if (type == "CLOSED-CAPTIONS")
            rendition.type = Rendition::Type::ClosedCaptions;
        else
            continue;
        rendition.group = attribute(list, "GROUP-ID");
        rendition.name = attribute(list, "NAME");
        rendition.language = attribute(list, "LANGUAGE");
        rendition.isDefault = attribute(list, "DEFAULT") == "YES";
        rendition.autoselect = attribute(list, "AUTOSELECT") == "YES";
        rendition.forced = attribute(list, "FORCED") == "YES";
        rendition.channels = static_cast<uint32_t>(strtoul(attribute(list, "CHANNELS").c_str(), nullptr, 10));
        auto uri = attribute(list, "URI");
        // Closed captions are always in the video.
        if (!uri.empty() && rendition.type != Rendition::Type::ClosedCaptions)
            rendition.uri = resolve(url, uri);
        rendition.instreamId = attribute(list, "INSTREAM-ID");
        renditions->push_back(rendition);
    }
    variants.clear();
    for (size_t index = 0; index < all.size(); ++index) {
        if (!startsWith(all[index], "#EXT-X-STREAM-INF:"))
            continue;
        auto list = attributes(all[index].substr(18));
        Variant variant;
        variant.bandwidth = static_cast<uint32_t>(strtoul(attribute(list, "BANDWIDTH").c_str(), nullptr, 10));
        auto resolution = attribute(list, "RESOLUTION");
        size_t by = resolution.find('x');
        if (by != std::string::npos) {
            variant.width = static_cast<uint32_t>(strtoul(resolution.c_str(), nullptr, 10));
            variant.height = static_cast<uint32_t>(strtoul(resolution.c_str() + by + 1, nullptr, 10));
        }
        variant.frameRate = strtod(attribute(list, "FRAME-RATE").c_str(), nullptr);
        auto codecs = attribute(list, "CODECS");
        variant.videoCodec = videoCodec(codecs);
        variant.audioOnly = !variant.height && variant.videoCodec.empty();
        for (auto& entry : codecList(codecs)) {
            if (isAudioCodec(entry))
                variant.audioCodecs.push_back(entry);
        }
        variant.audioGroup = attribute(list, "AUDIO");
        variant.subtitlesGroup = attribute(list, "SUBTITLES");
        auto captions = attribute(list, "CLOSED-CAPTIONS");
        variant.captionsGroup = captions == "NONE" ? std::string() : captions;
        auto group = attribute(list, "VIDEO");
        auto name = videoNames.find(group);
        variant.name = name != videoNames.end() && !name->second.empty() ? name->second : group;
        // The URI is the next line that isn't a tag or a comment.
        for (size_t next = index + 1; next < all.size(); ++next) {
            if (all[next].empty() || all[next][0] == '#')
                continue;
            variant.uri = resolve(url, all[next]);
            break;
        }
        if (!variant.uri.empty())
            variants.push_back(variant);
    }
    if (variants.empty()) {
        error = "a master playlist with no variants";
        return false;
    }
    return true;
}

bool parseMedia(const std::string& text, const std::string& url, MediaPlaylist& playlist, std::string& error)
{
    auto all = lines(text);
    if (all.empty() || !startsWith(all[0], "#EXTM3U")) {
        error = "not an HLS playlist";
        return false;
    }
    playlist = MediaPlaylist { };
    std::string init;
    ByteRange initRange;
    Key initKey;
    std::string title;
    double duration = 0;
    double programTime = -1;
    bool discontinuity = false;
    bool haveDuration = false;
    bool gap = false;
    uint64_t sequence = 0;
    uint64_t discontinuities = 0;
    uint64_t discontinuityBase = 0;
    Key key;
    unsigned keysInRun = 0;
    bool haveRange = false;
    ByteRange range;
    // The last segment's range and URI, for a BYTERANGE with no offset.
    bool haveLastRange = false;
    ByteRange lastRange;
    std::string lastRangeUri;
    std::vector<bool> titledLive;
    // A title that isn't "live" marks an ad on a playlist that says it is Twitch's, and on any
    // playlist when it reads like an ad's ("Amazon|<id>"), so "no desc" and the like aren't ads.
    bool twitch = false;
    std::vector<bool> barTitle;
    // Count resolved URLs and inherited MAP and KEY strings before copying them into each segment.
    constexpr size_t kMaxSegmentStrings = 32 * 1024 * 1024;
    uint64_t stringBytes = 0;
    auto keyBytes = [](const Key& value) {
        return static_cast<uint64_t>(value.uri.size()) + value.method.size() + value.format.size();
    };
    for (auto& line : all) {
        if (line.empty())
            continue;
        if (line[0] != '#') {
            Segment segment;
            segment.sequence = playlist.firstSequence + sequence++;
            segment.uri = resolve(url, line);
            stringBytes += keyBytes(key) + keyBytes(initKey) + init.size() + segment.uri.size();
            if (stringBytes > kMaxSegmentStrings) {
                error = "the playlist's segment strings exceed 32 MiB";
                return false;
            }
            segment.init = init;
            segment.initRange = initRange;
            segment.initKey = initKey;
            segment.duration = haveDuration ? duration : playlist.targetDuration;
            segment.discontinuity = discontinuity;
            segment.discontinuitySequence = discontinuityBase + discontinuities;
            segment.key = key;
            if (haveRange) {
                // No offset: on from the last range, which has to be of the same resource.
                if (range.offset == std::numeric_limits<uint64_t>::max()) {
                    if (!haveLastRange || lastRangeUri != segment.uri) {
                        error = "a BYTERANGE with no offset after no range of the same URI";
                        return false;
                    }
                    range.offset = lastRange.offset + lastRange.length;
                    if (range.length > std::numeric_limits<uint64_t>::max() - range.offset) {
                        error = "a BYTERANGE that ends past 64 bits";
                        return false;
                    }
                }
                segment.range = range;
                lastRange = range;
                lastRangeUri = segment.uri;
                haveLastRange = true;
            } else
                haveLastRange = false;
            segment.ad = haveDuration && !title.empty() && title != "live";
            segment.programTime = programTime;
            segment.gap = gap;
            playlist.segments.push_back(std::move(segment));
            titledLive.push_back(haveDuration && title == "live");
            barTitle.push_back(title.find('|') != std::string::npos);
            haveDuration = discontinuity = haveRange = gap = false;
            programTime = -1;
            keysInRun = 0;
        } else if (startsWith(line, "#EXTINF:")) {
            haveDuration = readDuration(line.c_str() + 8, duration);
            size_t comma = line.find(',');
            title = comma == std::string::npos ? std::string() : line.substr(comma + 1);
        } else if (startsWith(line, "#EXT-X-TARGETDURATION:"))
            readDuration(line.c_str() + 22, playlist.targetDuration);
        else if (startsWith(line, "#EXT-X-MEDIA-SEQUENCE:"))
            playlist.firstSequence = strtoull(line.c_str() + 22, nullptr, 10);
        else if (startsWith(line, "#EXT-X-MAP:")) {
            auto list = attributes(line.substr(11));
            init = resolve(url, attribute(list, "URI"));
            initRange = ByteRange { };
            initKey = key;
            auto mapRange = attribute(list, "BYTERANGE");
            if (!mapRange.empty() && !byteRange(mapRange, nullptr, initRange)) {
                error = "an EXT-X-MAP BYTERANGE that doesn't read";
                return false;
            }
        } else if (startsWith(line, "#EXT-X-DISCONTINUITY-SEQUENCE:"))
            discontinuityBase = strtoull(line.c_str() + 30, nullptr, 10);
        else if (startsWith(line, "#EXT-X-DISCONTINUITY")) {
            discontinuity = true;
            ++discontinuities;
        } else if (startsWith(line, "#EXT-X-BYTERANGE:")) {
            auto text = line.substr(17);
            // The offset gets filled in with the segment's URI known.
            bool hasOffset = text.find('@') != std::string::npos;
            ByteRange dummy;
            if (!byteRange(text, &dummy, range)) {
                error = "an EXT-X-BYTERANGE that doesn't read";
                return false;
            }
            if (!hasOffset)
                range.offset = std::numeric_limits<uint64_t>::max();
            haveRange = true;
        } else if (startsWith(line, "#EXT-X-KEY:")) {
            auto list = attributes(line.substr(11));
            auto method = attribute(list, "METHOD");
            auto format = attribute(list, "KEYFORMAT");
            // Several keys in a row are one per KEYFORMAT for the same segments, and the identity
            // one is the one to keep.
            bool sameRun = keysInRun++ > 0;
            if (sameRun && !key.method.empty() && key.format.empty() && !format.empty() && format != "identity")
                continue;
            key = Key { };
            if (method != "NONE") {
                key.method = method;
                key.uri = resolve(url, attribute(list, "URI"));
                key.format = attribute(list, "KEYFORMAT");
                if (key.format == "identity")
                    key.format.clear();
                auto iv = attribute(list, "IV");
                key.hasIv = !iv.empty() && hexBytes(iv, key.iv);
                if (!iv.empty() && !key.hasIv) {
                    error = "an EXT-X-KEY IV that doesn't read";
                    return false;
                }
            }
        } else if (startsWith(line, "#EXT-X-GAP"))
            gap = true;
        else if (startsWith(line, "#EXT-X-I-FRAMES-ONLY"))
            playlist.iFramesOnly = true;
        else if (startsWith(line, "#EXT-X-ENDLIST"))
            playlist.ended = true;
        else if (startsWith(line, "#EXT-X-PLAYLIST-TYPE:EVENT"))
            playlist.event = true;
        else if (startsWith(line, "#EXT-X-PROGRAM-DATE-TIME:"))
            programTime = parseDate(line.substr(25));
        else if (startsWith(line, "#EXT-X-START:")) {
            auto offset = attribute(attributes(line.substr(13)), "TIME-OFFSET");
            if (!offset.empty())
                playlist.startOffset = strtod(offset.c_str(), nullptr);
        } else if (startsWith(line, "#EXT-X-TWITCH-LIVE-SEQUENCE:")) {
            twitch = true;
            playlist.liveSequence = strtoll(line.c_str() + 28, nullptr, 10);
            playlist.liveSequenceAt = playlist.firstSequence + sequence;
        } else if (startsWith(line, "#EXT-X-DATERANGE:")) {
            auto list = attributes(line.substr(17));
            if (attribute(list, "CLASS") != "twitch-stitched-ad")
                continue;
            twitch = true;
            AdCue cue;
            cue.id = attribute(list, "ID");
            cue.start = parseDate(attribute(list, "START-DATE"));
            cue.duration = strtod(attribute(list, "DURATION").c_str(), nullptr);
            cue.rollType = attribute(list, "X-TV-TWITCH-AD-ROLL-TYPE");
            cue.podPosition = static_cast<int>(strtol(attribute(list, "X-TV-TWITCH-AD-POD-POSITION").c_str(), nullptr, 10));
            cue.podLength = static_cast<int>(strtol(attribute(list, "X-TV-TWITCH-AD-POD-LENGTH").c_str(), nullptr, 10));
            cue.creative = attribute(list, "X-TV-TWITCH-AD-CREATIVE-ID");
            bool skip = cue.start < 0;
            for (auto& other : playlist.cues)
                skip |= other.id == cue.id;
            if (!skip)
                playlist.cues.push_back(cue);
        }
    }
    // A cue can come before or after the segments it covers. 10 ms of slack takes the dates'
    // rounding, and the live segment that starts where an ad ends stays out. A segment titled live
    // never goes in one: once a pre-roll's session switches to the broadcast's numbers, the window
    // lists live segments from under the ad with its cue still there.
    if (!twitch) {
        for (size_t at = 0; at < playlist.segments.size(); ++at)
            playlist.segments[at].ad = playlist.segments[at].ad && barTitle[at];
    }
    for (size_t at = 0; at < playlist.segments.size(); ++at) {
        auto& segment = playlist.segments[at];
        if (segment.programTime < 0 || titledLive[at])
            continue;
        for (size_t index = 0; index < playlist.cues.size(); ++index) {
            auto& cue = playlist.cues[index];
            if (segment.programTime >= cue.start - 0.01 && segment.programTime < cue.start + cue.duration - 0.01) {
                segment.cue = static_cast<int>(index);
                segment.ad = true;
                break;
            }
        }
    }
    return true;
}

int sameVariant(const Variant& old, const std::vector<Variant>& fresh)
{
    int named = -1;
    int alike = -1;
    unsigned namedCount = 0;
    unsigned alikeCount = 0;
    for (size_t index = 0; index < fresh.size(); ++index) {
        const Variant& variant = fresh[index];
        if (variant.name != old.name)
            continue;
        named = static_cast<int>(index);
        ++namedCount;
        if (variant.bandwidth == old.bandwidth && variant.width == old.width && variant.height == old.height
            && variant.frameRate == old.frameRate && variant.videoCodec == old.videoCodec && variant.audioGroup == old.audioGroup) {
            alike = static_cast<int>(index);
            ++alikeCount;
        }
    }
    if (namedCount == 1)
        return named;
    return alikeCount == 1 ? alike : -1;
}

} // namespace Media::Hls
