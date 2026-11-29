// Checks Hls parsing on the playlists a Jellyfin server sends LitefinU, written the way the server
// writes them: one muxed variant, a long query on every URI, "nodesc" titles, a VOD TS playlist
// at version 3 and an fMP4 one at version 7 with its init as segment -1.

#include "Hls.h"

#include <cmath>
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

const std::string kBase = "http://jellyfin.test:8096/videos/0123abcd/";
const std::string kMasterUrl = kBase + "master.m3u8?DeviceId=litefinu&MediaSourceId=0123abcd&AudioStreamIndex=2&ApiKey=TOKEN";

std::string query(const std::string& container)
{
    return "?DeviceId=litefinu&MediaSourceId=0123abcd&VideoCodec=h264&AudioCodec=aac&AudioStreamIndex=2"
           "&VideoBitrate=7616000&AudioBitrate=384000&MaxFramerate=30&SegmentContainer="
        + container + "&SegmentLength=2&MinSegments=2&PlaySessionId=ps1&ApiKey=TOKEN";
}

std::string master(const std::string& container)
{
    return "#EXTM3U\n"
           "#EXT-X-STREAM-INF:BANDWIDTH=6472156,AVERAGE-BANDWIDTH=6472156,VIDEO-RANGE=SDR,"
           "CODECS=\"avc1.640028,mp4a.40.2\",RESOLUTION=1280x720,FRAME-RATE=30\n"
        + std::string("main.m3u8") + query(container) + "\n";
}

// 30.01 s: fifteen 2 s segments and a short last one, the way the server rounds the runtime.
std::string media(const std::string& container)
{
    bool fmp4 = container == "mp4";
    std::string text = "#EXTM3U\n#EXT-X-PLAYLIST-TYPE:VOD\n#EXT-X-VERSION:" + std::string(fmp4 ? "7" : "3")
        + "\n#EXT-X-TARGETDURATION:2\n#EXT-X-MEDIA-SEQUENCE:0\n";
    if (fmp4)
        text += "#EXT-X-MAP:URI=\"hls1/main/-1.mp4" + query(container) + "\"\n";
    for (int i = 0; i < 16; ++i) {
        text += i < 15 ? "#EXTINF:2.000000, nodesc\n" : "#EXTINF:0.010000, nodesc\n";
        text += "hls1/main/" + std::to_string(i) + "." + container + query(container) + "&runtimeTicks="
            + std::to_string(i * 20000000LL) + "&actualSegmentLengthTicks=" + (i < 15 ? "20000000" : "100000") + "\n";
    }
    return text + "#EXT-X-ENDLIST\n";
}

void shape(const std::string& container, const std::string& title)
{
    printf("%s\n", title.c_str());
    std::string text = master(container);
    std::vector<Media::Hls::Variant> variants;
    std::string error;
    check(Media::Hls::isMaster(text), "the master is a master");
    bool parsed = Media::Hls::parseMaster(text, kMasterUrl, variants, error);
    check(parsed && variants.size() == 1, "one variant " + error);
    if (variants.size() != 1)
        return;
    const auto& variant = variants[0];
    check(variant.videoCodec.rfind("avc1", 0) == 0 && variant.audioCodecs.size() == 1, "H.264 with one AAC track muxed in");
    check(variant.width == 1280 && variant.height == 720 && std::fabs(variant.frameRate - 30) < 0.01, "720p at 30");
    check(variant.uri == kBase + "main.m3u8" + query(container), "the variant resolves next to the master, query kept");

    Media::Hls::MediaPlaylist playlist;
    parsed = Media::Hls::parseMedia(media(container), variant.uri, playlist, error);
    check(parsed && playlist.ended && !playlist.event, "a VOD playlist with an end " + error);
    double total = 0;
    for (auto& segment : playlist.segments)
        total += segment.duration;
    check(playlist.segments.size() == 16 && std::fabs(total - 30.01) < 0.001, "16 segments, 30.01 s");
    if (playlist.segments.size() != 16)
        return;
    const auto& tenth = playlist.segments[10];
    check(tenth.uri.rfind(kBase + "hls1/main/10." + container + "?", 0) == 0 && tenth.uri.find("ApiKey=TOKEN") != std::string::npos,
        "segment 10 resolves under hls1/main with the token");
    check(tenth.uri.find("runtimeTicks=200000000&") != std::string::npos, "and its runtime ticks");
    if (container == "mp4")
        check(tenth.init == kBase + "hls1/main/-1.mp4" + query(container), "every segment has the -1 init, query kept");
    else
        check(tenth.init.empty(), "no init");
    check(tenth.key.method.empty() || tenth.key.method == "NONE", "no key");
}

} // namespace

int main()
{
    shape("ts", "TS, LitefinU's first row when the engine plays HLS");
    shape("mp4", "fMP4, Litefin's own first row");
    if (failures) {
        printf("%d checks failed\n", failures);
        return 1;
    }
    printf("all Jellyfin playlist checks passed\n");
    return 0;
}
