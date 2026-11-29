// Checks Hls parsing on playlists in the shape RedditU's fixtures give v.redd.it: a signed master
// with two audio groups and a WebVTT subtitles group, five H.264 variants, and CMAF renditions
// that are byte ranges of one file with the init as an EXT-X-MAP byte range.

#include "Hls.h"

#include <cstdio>
#include <string>
#include <vector>

namespace {

int failures = 0;

void check(bool ok, const std::string& what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what.c_str());
    if (!ok)
        ++failures;
}

const std::string kBase = "https://v.redd.it/abc123/";
const std::string kMasterUrl = kBase + "HLSPlaylist.m3u8?a=1700000000%2CSIG&v=1&f=sd";

std::string master()
{
    std::string text = "#EXTM3U\n#EXT-X-VERSION:6\n#EXT-X-INDEPENDENT-SEGMENTS\n"
        "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"audio-64\",NAME=\"Audio\",LANGUAGE=\"en\",DEFAULT=YES,AUTOSELECT=YES,CHANNELS=\"2\",URI=\"HLS_AUDIO_64.m3u8\"\n"
        "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"audio-128\",NAME=\"Audio\",LANGUAGE=\"en\",DEFAULT=YES,AUTOSELECT=YES,CHANNELS=\"2\",URI=\"HLS_AUDIO_128.m3u8\"\n"
        "#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID=\"subs\",NAME=\"English\",LANGUAGE=\"en\",DEFAULT=YES,AUTOSELECT=YES,FORCED=NO,URI=\"HLS_SUBS_en.m3u8\"\n";
    const int rows[5][3] = { { 270, 480, 380000 }, { 360, 640, 620000 }, { 480, 854, 1100000 }, { 720, 1280, 2400000 }, { 1080, 1920, 4800000 } };
    for (auto& row : rows) {
        text += "#EXT-X-STREAM-INF:BANDWIDTH=" + std::to_string(row[2]) + ",RESOLUTION=" + std::to_string(row[1]) + "x"
            + std::to_string(row[0]) + ",CODECS=\"avc1.4d401f,mp4a.40.2\",FRAME-RATE=30.000,AUDIO=\""
            + (row[0] < 480 ? "audio-64" : "audio-128") + "\",SUBTITLES=\"subs\"\n";
        text += "HLS_" + std::to_string(row[0]) + ".m3u8\n";
    }
    return text;
}

std::string cmaf(const std::string& name)
{
    std::string text = "#EXTM3U\n#EXT-X-VERSION:7\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:0\n#EXT-X-PLAYLIST-TYPE:VOD\n"
                       "#EXT-X-INDEPENDENT-SEGMENTS\n#EXT-X-MAP:URI=\"CMAF_"
        + name + ".mp4\",BYTERANGE=\"812@0\"\n";
    unsigned at = 812;
    for (int i = 0; i < 3; ++i) {
        unsigned length = 40000 + i * 13;
        text += "#EXTINF:4.000,\n#EXT-X-BYTERANGE:" + std::to_string(length) + "@" + std::to_string(at) + "\nCMAF_" + name + ".mp4\n";
        at += length;
    }
    return text + "#EXT-X-ENDLIST\n";
}

} // namespace

int main()
{
    printf("master\n");
    std::vector<Media::Hls::Variant> variants;
    std::vector<Media::Hls::Rendition> renditions;
    std::string error;
    check(Media::Hls::isMaster(master()), "the master is a master");
    bool parsed = Media::Hls::parseMaster(master(), kMasterUrl, variants, error, &renditions);
    check(parsed && variants.size() == 5, "five variants " + error);
    check(renditions.size() == 3, "three renditions");
    if (variants.size() != 5 || renditions.size() != 3)
        return 1;
    check(variants[0].height == 270 && variants[4].height == 1080 && variants[3].width == 1280, "heights 270 to 1080");
    check(variants[3].videoCodec.rfind("avc1", 0) == 0 && variants[3].audioCodecs.size() == 1, "H.264 and one AAC codec");
    check(variants[0].audioGroup == "audio-64" && variants[3].audioGroup == "audio-128", "each variant names its audio group");
    check(variants[3].subtitlesGroup == "subs", "and the subtitles group");
    check(variants[3].uri == kBase + "HLS_720.m3u8", "a variant resolves next to the master, without the master's query");
    check(renditions[1].type == Media::Hls::Rendition::Type::Audio && renditions[1].group == "audio-128" && renditions[1].isDefault
            && renditions[1].uri == kBase + "HLS_AUDIO_128.m3u8",
        "the 128 audio rendition, default, resolved");
    check(renditions[2].type == Media::Hls::Rendition::Type::Subtitles && renditions[2].language == "en", "an English subtitles rendition");

    for (const char* name : { "720", "AUDIO_128" }) {
        printf("CMAF %s\n", name);
        Media::Hls::MediaPlaylist playlist;
        parsed = Media::Hls::parseMedia(cmaf(name), kBase + "HLS_" + name + ".m3u8", playlist, error);
        check(parsed && playlist.ended && playlist.segments.size() == 3, "three segments and an end " + error);
        if (playlist.segments.size() != 3)
            continue;
        const auto& second = playlist.segments[1];
        std::string file = kBase + "CMAF_" + name + ".mp4";
        check(second.uri == file, "segments are the one file");
        check(second.range.offset == 40812 && second.range.length == 40013, "the second segment's byte range");
        check(second.init == file && second.initRange.offset == 0 && second.initRange.length == 812, "the init is its first 812 bytes");
    }

    if (failures) {
        printf("%d checks failed\n", failures);
        return 1;
    }
    printf("all Reddit playlist checks passed\n");
    return 0;
}
