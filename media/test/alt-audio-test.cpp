// Mac checks for HLS audio renditions, keys and byte ranges in Hls and HlsStream, with no network
// and no FFmpeg. Every playlist here is written from RFC 8216, none is captured. A segment's body is
// its own path, so the order things came in reads back from the chunks, and an encrypted one is
// that path behind "enc:", which the stand-in decrypt takes off. The key is made up per run.
// How the backend clocks the two feeds is ffmpeg-backend-test's.
//   alt-audio-test

#include "Fetcher.h"
#include "Hls.h"
#include "HlsStream.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <thread>

using namespace Media;

namespace {

int failures = 0;

void check(bool ok, const std::string& what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what.c_str());
    if (!ok)
        ++failures;
}

const std::string kHost = "https://cdn.example";

class Server final : public Fetcher {
public:
    // A playlist or key whose body depends on the seconds since the server was made.
    using Body = std::function<std::string(double)>;

    void serve(const std::string& path, const std::string& body)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_bodies[path] = [body](double) { return body; };
    }
    void serve(const std::string& path, Body body)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_bodies[path] = std::move(body);
    }
    void missing(const std::string& path)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_missing.insert(path);
    }
    // Segments under prefix come back as "enc:" and their path.
    void encrypt(const std::string& prefix)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_encrypted = prefix;
    }

    Response get(const std::string& url, const std::atomic<bool>&) override
    {
        std::lock_guard<std::mutex> locker(m_lock);
        std::string path = url.compare(0, kHost.size(), kHost) ? url : url.substr(kHost.size());
        m_log.push_back(path);
        Response response;
        std::string body;
        auto found = m_bodies.find(path);
        if (m_missing.count(path)) {
            response.status = 404;
            body = "<html>not here</html>";
        } else if (found != m_bodies.end()) {
            response.status = 200;
            body = found->second(std::chrono::duration<double>(std::chrono::steady_clock::now() - m_start).count());
        } else if (path.find(".m3u8") != std::string::npos || path.find(".key") != std::string::npos) {
            response.status = 404;
        } else {
            response.status = 200;
            body = (!m_encrypted.empty() && !path.compare(0, m_encrypted.size(), m_encrypted) ? "enc:" : "") + path;
        }
        response.body.assign(body.begin(), body.end());
        return response;
    }
    Response getRange(const std::string& url, uint64_t offset, uint64_t length, const std::atomic<bool>& stop) override
    {
        {
            std::lock_guard<std::mutex> locker(m_lock);
            m_ranges.push_back(std::to_string(offset) + "+" + std::to_string(length));
        }
        return Fetcher::getRange(url, offset, length, stop);
    }

    size_t count(const std::string& path)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return std::count(m_log.begin(), m_log.end(), path);
    }
    std::vector<std::string> ranges()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_ranges;
    }

private:
    std::mutex m_lock;
    std::chrono::steady_clock::time_point m_start { std::chrono::steady_clock::now() };
    std::map<std::string, Body> m_bodies;
    std::set<std::string> m_missing;
    std::string m_encrypted;
    std::vector<std::string> m_log;
    std::vector<std::string> m_ranges;
};

class Collector final : public HlsStream::Client {
public:
    struct Got {
        bool init;
        bool alt;
        std::string body;
        uint64_t sequence;
        double start;
        bool discontinuity;
        uint64_t discontinuitySequence;
        int variant;
    };

    std::mutex lock;
    std::vector<Got> got;
    std::vector<HlsStream::AudioTracks> audio;
    std::vector<std::string> failures;
    // What seeked() heard: "to 7 at 3 onto /video/360/index.m3u8 fetched".
    std::vector<std::string> seeks;
    // Body sizes fetched() saw for keys.
    std::vector<size_t> keyBodies;
    int endings { 0 };
    bool live { false };
    // Called with each chunk, on the stream's thread.
    std::function<void(const Got&)> onChunk;

    void variants(const std::vector<Hls::Variant>&) override { }
    void playlist(bool isLive, double) override { live = isLive; }
    bool chunk(const HlsStream::Chunk& chunk) override
    {
        Got one { chunk.init, chunk.altAudio, std::string(chunk.data, chunk.data + chunk.size), chunk.sequence, chunk.start,
            chunk.discontinuity, chunk.discontinuitySequence, chunk.variant };
        {
            std::lock_guard<std::mutex> locker(lock);
            got.push_back(one);
        }
        if (onChunk)
            onChunk(one);
        return true;
    }
    double ahead() override { return 0; }
    void failed(int, const std::string& url, const std::string&, const std::string& message) override
    {
        std::lock_guard<std::mutex> locker(lock);
        failures.push_back(url + ": " + message);
    }
    void ended() override
    {
        std::lock_guard<std::mutex> locker(lock);
        ++endings;
    }
    void fetched(HlsStream::Fetch what, uint64_t, const Response& response) override
    {
        std::lock_guard<std::mutex> locker(lock);
        if (what == HlsStream::Fetch::Key)
            keyBodies.push_back(response.body.size());
    }
    void audioChanged(const HlsStream::AudioTracks& tracks) override
    {
        std::lock_guard<std::mutex> locker(lock);
        audio.push_back(tracks);
    }
    void seeked(double startTime, uint64_t sequence, double, bool, const Hls::Variant* variant, bool fetched) override
    {
        std::lock_guard<std::mutex> locker(lock);
        seeks.push_back("to " + std::to_string(static_cast<int>(startTime)) + " at " + std::to_string(sequence)
            + (variant ? " onto " + variant->uri.substr(variant->uri.find("/video/")) : std::string()) + (fetched ? " fetched" : ""));
    }

    bool finished()
    {
        std::lock_guard<std::mutex> locker(lock);
        return endings || !failures.empty();
    }
    // The media chunks' bodies, file names only, an "i" for an init, in the order they came.
    std::string order()
    {
        std::lock_guard<std::mutex> locker(lock);
        std::string text;
        for (auto& one : got) {
            std::string name = one.body.substr(one.body.rfind('/') + 1);
            text += (text.empty() ? "" : " ") + name.substr(0, name.find('.'));
        }
        return text;
    }
    std::vector<Got> alt()
    {
        std::lock_guard<std::mutex> locker(lock);
        std::vector<Got> list;
        std::copy_if(got.begin(), got.end(), std::back_inserter(list), [](const Got& one) { return one.alt && !one.init; });
        return list;
    }
    std::vector<Got> main()
    {
        std::lock_guard<std::mutex> locker(lock);
        std::vector<Got> list;
        std::copy_if(got.begin(), got.end(), std::back_inserter(list), [](const Got& one) { return !one.alt && !one.init; });
        return list;
    }
    std::string failureText()
    {
        std::lock_guard<std::mutex> locker(lock);
        std::string text;
        for (auto& failure : failures)
            text += failure + "\n";
        return text;
    }
};

// Plays url with separate audio on until it ends, fails or seconds pass. setup runs on the stream
// before it starts.
void play(Server& server, Collector& collector, const std::string& url, double seconds,
    const std::function<void(HlsStream&)>& setup = nullptr, int variant = 0, double startTime = 0)
{
    HlsStream stream(server, collector, 100, 1080);
    stream.setSeparateAudio(true);
    if (setup)
        setup(stream);
    stream.start(kHost + url, startTime, variant);
    for (int wait = 0; wait < seconds * 50 && !collector.finished(); ++wait)
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    stream.stop();
}

// A VOD media playlist of count segments named prefix0 and on, each seconds long. head goes after
// the header, and before is a tag put in front of the segment numbered by its key.
std::string vod(const std::string& prefix, int count, double seconds, const std::string& head = "",
    std::map<int, std::string> before = { }, bool ended = true)
{
    char duration[32];
    snprintf(duration, sizeof(duration), "%.3f", seconds);
    std::string text = "#EXTM3U\n#EXT-X-VERSION:7\n#EXT-X-TARGETDURATION:" + std::to_string(static_cast<int>(std::ceil(seconds)))
        + "\n#EXT-X-PLAYLIST-TYPE:VOD\n" + head;
    for (int index = 0; index < count; ++index) {
        if (before.count(index))
            text += before[index];
        text += std::string("#EXTINF:") + duration + ",\n" + prefix + std::to_string(index) + "\n";
    }
    return text + (ended ? "#EXT-X-ENDLIST\n" : "");
}

std::string fmp4(const std::string& prefix, int count, double seconds, std::map<int, std::string> before = { })
{
    std::string text = vod(prefix, count, seconds, "#EXT-X-MAP:URI=\"init.mp4\"\n", before);
    for (size_t at = 0; (at = text.find(prefix, at)) != std::string::npos; at += prefix.size())
        if (text[at + prefix.size()] >= '0' && text[at + prefix.size()] <= '9')
            text.insert(text.find('\n', at), ".m4s");
    return text;
}

const std::string kAudioMedia
    = "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"aac\",NAME=\"English\",LANGUAGE=\"en\",DEFAULT=YES,AUTOSELECT=YES,CHANNELS=\"2\",URI=\"audio/en/index.m3u8\"\n"
      "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"aac\",NAME=\"Deutsch\",LANGUAGE=\"de\",AUTOSELECT=YES,CHANNELS=\"6\",URI=\"audio/de/index.m3u8\"\n";

std::string master(const std::string& media, const std::string& group = "aac")
{
    return "#EXTM3U\n#EXT-X-VERSION:7\n" + media
        + "#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720,CODECS=\"avc1.64001f,mp4a.40.2\",AUDIO=\"" + group + "\"\n"
          "video/720/index.m3u8\n"
          "#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS=\"avc1.64001e,mp4a.40.2\",AUDIO=\""
        + group + "\"\nvideo/360/index.m3u8\n";
}

std::string noDefault(std::string text)
{
    text.erase(text.find("DEFAULT=YES,"), 12);
    return text;
}

bool contains(const std::string& text, const std::string& part)
{
    return text.find(part) != std::string::npos;
}

void parsing()
{
    printf("parsing\n");
    std::string text = "#EXTM3U\n#EXT-X-VERSION:7\n"
                       "#EXT-X-SESSION-DATA:DATA-ID=\"com.example.title\",VALUE=\"A title\"\n"
                       "#EXT-X-SOMETHING-NEW:YES\n"
        + kAudioMedia
        + "#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID=\"subs\",NAME=\"English\",LANGUAGE=\"en\",FORCED=NO,URI=\"subs/en.m3u8\"\n"
          "#EXT-X-MEDIA:TYPE=CLOSED-CAPTIONS,GROUP-ID=\"cc\",NAME=\"English\",INSTREAM-ID=\"CC1\"\n"
          "#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720,CODECS=\"avc1.64001f,mp4a.40.2\",AUDIO=\"aac\",SUBTITLES=\"subs\",CLOSED-CAPTIONS=\"cc\"\n"
          "video/720/index.m3u8\n"
          "#EXT-X-I-FRAME-STREAM-INF:BANDWIDTH=90000,RESOLUTION=1280x720,CODECS=\"avc1.64001f\",URI=\"video/720/iframes.m3u8\"\n"
          "#EXT-X-STREAM-INF:BANDWIDTH=200000,CODECS=\"mp4a.40.5,ac-3\",CLOSED-CAPTIONS=NONE\n"
          "audio/only.m3u8\n";
    std::vector<Hls::Variant> variants;
    std::vector<Hls::Rendition> renditions;
    std::string error;
    check(Hls::parseMaster(text, kHost + "/master.m3u8", variants, error, &renditions), "a master with every kind of EXT-X-MEDIA parses");
    check(variants.size() == 2, "I-frame variants and session data stay out of the variants");
    check(variants.size() == 2 && variants[0].audioGroup == "aac" && variants[0].subtitlesGroup == "subs" && variants[0].captionsGroup == "cc",
        "the variant names its groups");
    check(variants.size() == 2 && variants[0].audioCodecs == std::vector<std::string> { "mp4a.40.2" } && variants[0].videoCodec == "avc1",
        "and its audio codecs apart from its video one");
    check(variants.size() == 2 && variants[1].audioOnly && variants[1].captionsGroup.empty()
            && variants[1].audioCodecs == std::vector<std::string> { "mp4a.40.5", "ac-3" },
        "CLOSED-CAPTIONS=NONE names no group, and every audio codec is kept");
    check(renditions.size() == 4, "four renditions");
    if (renditions.size() == 4) {
        auto& en = renditions[0];
        check(en.type == Hls::Rendition::Type::Audio && en.group == "aac" && en.name == "English" && en.language == "en" && en.isDefault
                && en.autoselect && en.channels == 2 && en.uri == kHost + "/audio/en/index.m3u8",
            "an audio rendition's attributes, its URI resolved");
        check(!renditions[1].isDefault && renditions[1].channels == 6, "CHANNELS 6, no DEFAULT");
        check(renditions[2].type == Hls::Rendition::Type::Subtitles && renditions[2].uri == kHost + "/subs/en.m3u8" && !renditions[2].forced,
            "subtitles kept with their URI");
        check(renditions[3].type == Hls::Rendition::Type::ClosedCaptions && renditions[3].uri.empty() && renditions[3].instreamId == "CC1",
            "closed captions with their INSTREAM-ID and no URI");
    }

    std::string media = "#EXTM3U\n#EXT-X-VERSION:7\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:20\n"
                        "#EXT-X-DISCONTINUITY-SEQUENCE:5\n#EXT-X-UNKNOWN-TAG:1\n"
                        "#EXT-X-MAP:URI=\"main.mp4\",BYTERANGE=\"720@0\"\n"
                        "#EXT-X-KEY:METHOD=AES-128,URI=\"one.key\",IV=0x0102\n"
                        "#EXTINF:4.0,\n#EXT-X-BYTERANGE:1000@720\nmain.mp4\n"
                        "#EXTINF:4.0,\n#EXT-X-BYTERANGE:500\nmain.mp4\n"
                        "#EXT-X-DISCONTINUITY\n"
                        "#EXT-X-KEY:METHOD=AES-128,URI=\"two.key\"\n"
                        "#EXT-X-KEY:METHOD=AES-128,URI=\"skd://other\",KEYFORMAT=\"com.example.drm\"\n"
                        "#EXTINF:4.0,\nb.mp4\n"
                        "#EXT-X-KEY:METHOD=NONE\n"
                        "#EXTINF:4.0,\nc.mp4\n"
                        "#EXT-X-ENDLIST\n";
    Hls::MediaPlaylist playlist;
    check(Hls::parseMedia(media, kHost + "/v/index.m3u8", playlist, error), "a media playlist with ranges, keys and a discontinuity sequence parses");
    auto& segments = playlist.segments;
    check(segments.size() == 4, "four segments, the unknown tag skipped");
    if (segments.size() == 4) {
        check(segments[0].init == kHost + "/v/main.mp4" && segments[0].initRange.offset == 0 && segments[0].initRange.length == 720,
            "the MAP's byte range");
        check(segments[0].range.offset == 720 && segments[0].range.length == 1000 && segments[1].range.offset == 1720
                && segments[1].range.length == 500,
            "a byte range with no offset follows on from the last");
        check(segments[0].key.method == "AES-128" && segments[0].key.uri == kHost + "/v/one.key" && segments[0].key.hasIv
                && segments[0].key.iv[14] == 1 && segments[0].key.iv[15] == 2 && segments[0].key.iv[0] == 0,
            "a short IV lines up on the right");
        check(segments[1].key.uri == segments[0].key.uri, "the key stays for the next segment");
        check(segments[2].key.uri == kHost + "/v/two.key" && !segments[2].key.hasIv && segments[2].key.format.empty(),
            "a new key turns over, and another KEYFORMAT for the same segments is passed over");
        check(segments[3].key.method.empty(), "METHOD=NONE turns encryption off");
        check(segments[0].discontinuitySequence == 5 && segments[1].discontinuitySequence == 5 && segments[2].discontinuitySequence == 6
                && segments[2].discontinuity,
            "the discontinuity sequence counts on from the tag");
        check(segments[0].initKey.method.empty(), "the MAP came before any key");
    }

    std::string mismatched = "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXTINF:4.0,\n#EXT-X-BYTERANGE:1000@0\na.ts\n"
                             "#EXTINF:4.0,\n#EXT-X-BYTERANGE:1000\nb.ts\n";
    check(!Hls::parseMedia(mismatched, kHost + "/v/index.m3u8", playlist, error), "a byte range with no offset on another URI is refused");
    std::string badIv = "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-KEY:METHOD=AES-128,URI=\"k\",IV=0xZZ\n#EXTINF:4.0,\na.ts\n";
    check(!Hls::parseMedia(badIv, kHost + "/v/index.m3u8", playlist, error), "an IV that isn't hex is refused");
    std::string iframes = "#EXTM3U\n#EXT-X-VERSION:4\n#EXT-X-TARGETDURATION:4\n#EXT-X-I-FRAMES-ONLY\n#EXTINF:4.0,\n#EXT-X-BYTERANGE:900@0\na.ts\n";
    check(Hls::parseMedia(iframes, kHost + "/v/i.m3u8", playlist, error) && playlist.iFramesOnly, "EXT-X-I-FRAMES-ONLY is marked");
}

void choosing()
{
    printf("choosing a rendition\n");
    std::vector<Hls::Rendition> group(2);
    group[0].name = "English";
    group[0].language = "en";
    group[1].name = "Deutsch";
    group[1].language = "de";
    check(HlsStream::chooseAudio(group, "", "") == 0, "the first with no DEFAULT and no language");
    check(HlsStream::chooseAudio(group, "", "de-DE") == 1, "the console's language by its primary subtag");
    check(HlsStream::chooseAudio(group, "", "fr") == 0, "a language none has falls back to the first");
    group[0].isDefault = true;
    check(HlsStream::chooseAudio(group, "", "de") == 0, "DEFAULT=YES before the language");
    check(HlsStream::chooseAudio(group, "Deutsch", "") == 1, "one asked for by name before DEFAULT");
    check(HlsStream::chooseAudio({ }, "", "en") == -1, "none in an empty group");
}

// The usual pair: 720p and 360p video, two-second fMP4 segments, and audio of segment seconds.
void serveVod(Server& server, int audioCount, double audioSeconds, const std::string& media = kAudioMedia)
{
    server.serve("/master.m3u8", master(media));
    server.serve("/video/720/index.m3u8", fmp4("v", 6, 2));
    server.serve("/video/360/index.m3u8", fmp4("s", 6, 2));
    server.serve("/audio/en/index.m3u8", fmp4("a", audioCount, audioSeconds));
    server.serve("/audio/de/index.m3u8", fmp4("d", audioCount, audioSeconds));
}

void fmp4Schedule()
{
    printf("fMP4 with EXT-X-MAP, audio segments longer than the video's\n");
    Server server;
    serveVod(server, 4, 3);
    Collector collector;
    play(server, collector, "/master.m3u8", 10);
    check(collector.order() == "init v0 init a0 v1 a1 v2 v3 a2 v4 a3 v5", "audio follows the video's position: " + collector.order());
    check(collector.endings == 1 && collector.failures.empty(), "ends once");
    auto alt = collector.alt();
    bool marked = alt.size() == 4;
    for (size_t index = 0; marked && index < alt.size(); ++index)
        marked = alt[index].start == 3.0 * index && alt[index].sequence == index && alt[index].discontinuitySequence == 0;
    check(marked, "each audio chunk is marked, with its own start and sequence");
    check(alt.size() == 4 && alt[0].discontinuity && !alt[1].discontinuity, "the first audio chunk starts the audio over");
    check(collector.got.size() > 2 && collector.got[2].init && collector.got[2].alt, "the audio's init goes with it");
    check(server.count("/audio/en/index.m3u8") == 1 && !server.count("/audio/de/index.m3u8"), "only the chosen rendition's playlist, once");
    check(collector.audio.size() == 1 && collector.audio[0].separate && collector.audio[0].chosen == 0
            && contains(collector.audio[0].reason, "\"English\" (en), 2 ch of 2 in audio group \"aac\", DEFAULT=YES, from its own playlist"),
        "the client hears what plays and why: " + (collector.audio.empty() ? std::string() : collector.audio[0].reason));
}

void shorterAudio()
{
    printf("audio segments shorter than the video's\n");
    Server server;
    serveVod(server, 12, 1);
    Collector collector;
    play(server, collector, "/master.m3u8", 10);
    check(collector.order() == "init v0 init a0 a1 v1 a2 a3 v2 a4 a5 v3 a6 a7 v4 a8 a9 v5 a10 a11", collector.order());
    check(collector.endings == 1, "ends once");
}

void tsSchedule()
{
    printf("TS segments, no init\n");
    Server server;
    server.serve("/master.m3u8", master(kAudioMedia));
    server.serve("/video/720/index.m3u8", vod("v", 3, 2));
    server.serve("/audio/en/index.m3u8", vod("a", 3, 2));
    Collector collector;
    play(server, collector, "/master.m3u8", 10);
    check(collector.order() == "v0 a0 v1 a1 v2 a2", collector.order());
    check(collector.endings == 1, "ends once");
}

void seekStart()
{
    printf("a start partway in\n");
    Server server;
    serveVod(server, 4, 3);
    Collector collector;
    play(server, collector, "/master.m3u8", 10, nullptr, 0, 7);
    check(collector.order() == "init v3 init a2 v4 a3 v5", "both start at the segment holding the time: " + collector.order());
    auto alt = collector.alt();
    check(!alt.empty() && alt[0].start == 6, "the audio's start is its own segment's");
}

void muxed()
{
    printf("a group entry with no URI\n");
    Server server;
    server.serve("/master.m3u8", master("#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"aac\",NAME=\"Main\",DEFAULT=YES,AUTOSELECT=YES\n"));
    server.serve("/video/720/index.m3u8", fmp4("v", 3, 2));
    Collector collector;
    play(server, collector, "/master.m3u8", 10);
    check(collector.order() == "init v0 v1 v2", "only the variant's segments: " + collector.order());
    check(collector.audio.size() == 1 && !collector.audio[0].separate && collector.audio[0].chosen == 0
            && contains(collector.audio[0].reason, "in the variant's segments"),
        "and the client hears its audio is in them");
}

void noGroup()
{
    printf("a master with no audio group\n");
    Server server;
    server.serve("/master.m3u8", "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720,CODECS=\"avc1.64001f,mp4a.40.2\"\n"
                                 "video/720/index.m3u8\n");
    server.serve("/video/720/index.m3u8", fmp4("v", 3, 2));
    Collector collector;
    play(server, collector, "/master.m3u8", 10);
    check(collector.order() == "init v0 v1 v2" && collector.audio.empty(), "plays as before, with no audio news");
}

void languages()
{
    printf("two languages\n");
    std::string media = noDefault(kAudioMedia);
    {
        Server server;
        serveVod(server, 2, 6, media);
        Collector collector;
        play(server, collector, "/master.m3u8", 10, [](HlsStream& stream) { stream.setAudioLanguage("de"); });
        check(server.count("/audio/de/index.m3u8") == 1 && !server.count("/audio/en/index.m3u8"), "the console's language");
        check(collector.audio.size() == 1 && collector.audio[0].chosen == 1 && contains(collector.audio[0].reason, "6 ch")
                && contains(collector.audio[0].reason, "the console's language"),
            collector.audio.empty() ? std::string("no audio news") : collector.audio[0].reason);
    }
    {
        Server server;
        serveVod(server, 2, 6, media);
        Collector collector;
        play(server, collector, "/master.m3u8", 10, [](HlsStream& stream) { stream.setAudioLanguage("fr"); });
        check(server.count("/audio/en/index.m3u8") == 1 && collector.audio.size() == 1 && contains(collector.audio[0].reason, "the first"),
            "DEFAULT missing and no match: the first");
    }
    {
        Server server;
        serveVod(server, 2, 6);
        Collector collector;
        HlsStream stream(server, collector, 100, 1080);
        stream.setSeparateAudio(true);
        stream.start(kHost + "/master.m3u8", 0, 0);
        for (int wait = 0; wait < 500 && !collector.finished(); ++wait)
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        stream.stop();
        // The way the backend switches: name one of the tracks it was told of, then start over.
        stream.setAudioRendition(1);
        collector.endings = 0;
        stream.start(kHost + "/master.m3u8", 6, 0);
        for (int wait = 0; wait < 500 && !collector.finished(); ++wait)
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        auto tracks = stream.audioTracks();
        stream.stop();
        check(server.count("/audio/de/index.m3u8") == 1 && tracks.chosen == 1 && contains(tracks.reason, "asked for"),
            "one asked for by index wins over DEFAULT from the next start");
        check(stream.renditions().size() == 2, "and the stream keeps the master's renditions");
    }
}

void missingRendition()
{
    printf("a rendition whose playlist is a 404\n");
    Server server;
    serveVod(server, 4, 3);
    server.missing("/audio/en/index.m3u8");
    Collector collector;
    play(server, collector, "/master.m3u8", 10);
    check(collector.order() == "init v0 v1 v2 v3 v4 v5", "the variant plays alone: " + collector.order());
    check(collector.failures.empty() && collector.endings == 1, "with no failure, to the end");
    check(collector.audio.size() == 2 && collector.audio[0].separate && !collector.audio[1].separate
            && contains(collector.audio[1].reason, "didn't load (HTTP 404), so the variant plays alone"),
        "the client hears it fell back: " + (collector.audio.size() < 2 ? std::string() : collector.audio[1].reason));
}

void discontinuities()
{
    printf("discontinuities\n");
    {
        Server server;
        server.serve("/master.m3u8", master(kAudioMedia));
        server.serve("/video/720/index.m3u8", fmp4("v", 6, 2, { { 3, "#EXT-X-DISCONTINUITY\n" } }));
        server.serve("/audio/en/index.m3u8", fmp4("a", 4, 3, { { 2, "#EXT-X-DISCONTINUITY\n" } }));
        Collector collector;
        play(server, collector, "/master.m3u8", 10);
        auto video = collector.main();
        auto alt = collector.alt();
        check(video.size() == 6 && video[2].discontinuitySequence == 0 && video[3].discontinuitySequence == 1 && video[3].discontinuity,
            "the video's discontinuity sequence");
        check(alt.size() == 4 && alt[1].discontinuitySequence == 0 && alt[2].discontinuitySequence == 1 && alt[2].discontinuity,
            "the audio's, at the same media time");
        check(collector.order() == "init v0 init a0 v1 a1 v2 v3 a2 v4 a3 v5", "video first at a discontinuity: " + collector.order());
    }
    {
        Server server;
        server.serve("/master.m3u8", master(kAudioMedia));
        server.serve("/video/720/index.m3u8", fmp4("v", 6, 2, { { 3, "#EXT-X-DISCONTINUITY\n" } }));
        server.serve("/audio/en/index.m3u8", fmp4("a", 4, 3));
        Collector collector;
        play(server, collector, "/master.m3u8", 10);
        auto alt = collector.alt();
        bool steady = alt.size() == 4;
        for (auto& one : alt)
            steady = steady && one.discontinuitySequence == 0;
        check(steady && !alt[2].discontinuity, "a discontinuity in the video's playlist only leaves the audio's alone");
        check(collector.endings == 1, "and both play out");
    }
}

void audioEndsFirst()
{
    printf("audio that ends first\n");
    Server server;
    serveVod(server, 5, 2);
    Collector collector;
    play(server, collector, "/master.m3u8", 10);
    check(collector.order() == "init v0 init a0 v1 a1 v2 a2 v3 a3 v4 a4 v5", "the video plays on: " + collector.order());
    check(collector.endings == 1 && collector.failures.empty(), "and ends once, with no failure");
}

// A live window of six one-second segments that moves on a segment a second, each segment dated.
// first is the number of the segment at second 0; ended adds ENDLIST from that second on.
Server::Body window(const std::string& prefix, uint64_t first, double endAt = -1)
{
    return [=](double elapsed) {
        uint64_t head = static_cast<uint64_t>(elapsed) + 6;
        std::string text = "#EXTM3U\n#EXT-X-VERSION:3\n#EXT-X-TARGETDURATION:1\n#EXT-X-MEDIA-SEQUENCE:" + std::to_string(first + head - 6) + "\n";
        for (uint64_t index = head - 6; index < head; ++index) {
            char date[64];
            snprintf(date, sizeof(date), "2026-10-04T12:00:%02u.000Z", static_cast<unsigned>(index % 60));
            text += std::string("#EXT-X-PROGRAM-DATE-TIME:") + date + "\n#EXTINF:1.000,\n" + prefix + std::to_string(first + index) + ".ts\n";
        }
        if (endAt >= 0 && elapsed >= endAt)
            text += "#EXT-X-ENDLIST\n";
        return text;
    };
}

void liveWindows()
{
    printf("live, sliding windows on both\n");
    Server server;
    server.serve("/master.m3u8", master(kAudioMedia));
    server.serve("/video/720/index.m3u8", window("v", 0));
    // The audio numbers its segments its own way; the dates line them up.
    server.serve("/audio/en/index.m3u8", window("a", 1000, 4));
    Collector collector;
    play(server, collector, "/master.m3u8", 20);
    auto video = collector.main();
    auto alt = collector.alt();
    check(collector.live, "live");
    check(!video.empty() && !alt.empty() && alt[0].sequence == video[0].sequence + 1000, "the audio starts at the video's date");
    bool following = true;
    for (size_t index = 1; index < alt.size(); ++index)
        following = following && alt[index].sequence == alt[index - 1].sequence + 1;
    check(alt.size() > 3 && following, "and follows its own window segment by segment");
    double videoEnd = video.empty() ? 0 : video.back().start + 1;
    double audioEnd = alt.empty() ? 0 : alt.back().start + 1;
    check(std::fabs(videoEnd - audioEnd) <= 1, "neither runs more than a segment ahead");
    check(collector.endings == 1 && collector.failures.empty(), "audio that ends ends the pair");
}

void variantSwitch()
{
    printf("variant switches\n");
    {
        Server server;
        serveVod(server, 4, 3);
        Collector collector;
        HlsStream stream(server, collector, 100, 1080);
        stream.setSeparateAudio(true);
        collector.onChunk = [&](const Collector::Got& one) {
            if (!one.alt && !one.init && one.sequence == 1 && one.variant == 0)
                stream.setVariant(1);
        };
        stream.start(kHost + "/master.m3u8", 0, 0);
        for (int wait = 0; wait < 500 && !collector.finished(); ++wait)
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        stream.stop();
        collector.onChunk = nullptr;
        check(collector.order() == "init v0 init a0 v1 a1 init s2 s3 a2 s4 a3 s5", "the same group's audio carries on: " + collector.order());
        check(server.count("/audio/en/index.m3u8") == 1 && collector.audio.size() == 1, "no new audio playlist, no audio news");
    }
    {
        Server server;
        serveVod(server, 4, 3);
        std::string text = master(kAudioMedia + "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"low\",NAME=\"English\",LANGUAGE=\"en\",DEFAULT=YES,URI=\"audio/low/index.m3u8\"\n");
        text.replace(text.rfind("AUDIO=\"aac\""), 11, "AUDIO=\"low\"");
        server.serve("/master.m3u8", text);
        server.serve("/audio/low/index.m3u8", fmp4("l", 4, 3));
        Collector collector;
        HlsStream stream(server, collector, 100, 1080);
        stream.setSeparateAudio(true);
        collector.onChunk = [&](const Collector::Got& one) {
            if (!one.alt && !one.init && one.sequence == 1 && one.variant == 0)
                stream.setVariant(1);
        };
        stream.start(kHost + "/master.m3u8", 0, 0);
        for (int wait = 0; wait < 500 && !collector.finished(); ++wait)
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        stream.stop();
        collector.onChunk = nullptr;
        check(collector.order() == "init v0 init a0 v1 a1 init s2 s3 init l2 s4 l3 s5",
            "another group's audio picks up where the last stopped: " + collector.order());
        auto alt = collector.alt();
        check(alt.size() == 4 && alt[2].discontinuity && alt[2].start == 6, "starting over, at its own segment's time");
        check(collector.audio.size() == 2 && contains(collector.audio[1].reason, "audio group \"low\""), "and the client hears of it");
    }
}

// Seeks on the stream's thread with separate audio: onto the other variant, onto another audio
// rendition, and after the end with the thread kept.
void seekInPlace()
{
    printf("seeks in place onto another variant, another rendition, and after the end\n");
    auto wait = [](Collector& collector, int endings) {
        for (int tries = 0; tries < 500; ++tries) {
            {
                std::lock_guard<std::mutex> locker(collector.lock);
                if (collector.endings >= endings || !collector.failures.empty())
                    return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    };
    auto endsWith = [](const std::string& text, const std::string& tail) {
        return text.size() >= tail.size() && !text.compare(text.size() - tail.size(), tail.size(), tail);
    };
    {
        Server server;
        serveVod(server, 4, 3);
        Collector collector;
        HlsStream stream(server, collector, 100, 1080);
        stream.setSeparateAudio(true);
        stream.setKeepAfterEnd(true);
        unsigned number = 0;
        collector.onChunk = [&](const Collector::Got& one) {
            if (!one.alt && !one.init && one.sequence == 1 && one.variant == 0 && !number)
                number = stream.seek(7, 1);
        };
        stream.start(kHost + "/master.m3u8", 0, 0);
        wait(collector, 1);
        collector.onChunk = nullptr;
        std::string first = collector.order();
        check(number && endsWith(first, "v1 init s3 init a2 s4 a3 s5"), "onto 360 at the segment holding 7 s, the audio's init again: " + first);
        check(collector.seeks.size() == 1 && collector.seeks[0] == "to 7 at 3 onto /video/360/index.m3u8 fetched",
            "the client hears where it went and that the playlist was fetched: " + (collector.seeks.empty() ? std::string() : collector.seeks[0]));
        check(stream.variant() == 1 && server.count("/master.m3u8") == 1 && server.count("/audio/en/index.m3u8") == 1,
            "no restart: the master and the audio's playlist once");
        auto main = collector.main();
        check(!main.empty() && main.back().variant == 1, "the chunks say 360");

        // The thread waits after the end, and a seek takes it back with the playlists it kept.
        check(collector.endings == 1, "ends once");
        unsigned again = stream.seek(1);
        wait(collector, 2);
        std::string second = collector.order();
        check(again > number && collector.endings == 2 && endsWith(second, "s5 init s0 init a0 s1 a1 s2 s3 a2 s4 a3 s5"),
            "a seek after the end goes on from 0 on the same thread: " + second);
        check(server.count("/video/360/index.m3u8") == 1 && server.count("/master.m3u8") == 1, "no playlist fetched again");
        check(collector.seeks.size() == 2 && collector.seeks[1] == "to 1 at 0", "and it says so");
        stream.stop();
        check(!stream.seek(3), "no seek after stop()");
    }
    {
        Server server;
        serveVod(server, 4, 3);
        Collector collector;
        HlsStream stream(server, collector, 100, 1080);
        stream.setSeparateAudio(true);
        bool asked = false;
        collector.onChunk = [&](const Collector::Got& one) {
            if (!one.alt && !one.init && one.sequence == 1 && !asked) {
                asked = true;
                stream.setAudioRendition(1);
                stream.seek(7, HlsStream::kKeepVariant, true);
            }
        };
        stream.start(kHost + "/master.m3u8", 0, 0);
        wait(collector, 1);
        stream.stop();
        collector.onChunk = nullptr;
        std::string order = collector.order();
        check(endsWith(order, "v1 init v3 init d2 v4 d3 v5"), "Deutsch from the seek's time, the video's init again: " + order);
        check(server.count("/audio/de/index.m3u8") == 1 && server.count("/video/720/index.m3u8") == 1 && server.count("/master.m3u8") == 1,
            "only the new rendition's playlist fetched");
        check(collector.audio.size() == 2 && collector.audio[1].chosen == 1, "the client hears Deutsch plays");
        check(collector.seeks.size() == 1 && collector.seeks[0] == "to 7 at 3", "the variant stays: " + (collector.seeks.empty() ? std::string() : collector.seeks[0]));
        auto alt = collector.alt();
        check(alt.size() > 1 && alt.back().body.find("/audio/de/") != std::string::npos && alt[alt.size() - 2].discontinuity
                && !alt.back().discontinuity,
            "Deutsch starts over at the seek and follows on");
    }
    {
        // Without the thread kept, the end turns seeks down and start() is the way.
        Server server;
        serveVod(server, 4, 3);
        Collector collector;
        HlsStream stream(server, collector, 100, 1080);
        stream.setSeparateAudio(true);
        stream.start(kHost + "/master.m3u8", 0, 0);
        wait(collector, 1);
        check(collector.endings == 1 && !stream.seek(1), "kept off: a seek after the end is turned down");
        stream.stop();
    }
}

void offSwitch()
{
    printf("separate audio off\n");
    Server server;
    serveVod(server, 4, 3);
    Collector collector;
    play(server, collector, "/master.m3u8", 10, [](HlsStream& stream) { stream.setSeparateAudio(false); });
    check(collector.order() == "init v0 v1 v2 v3 v4 v5" && !server.count("/audio/en/index.m3u8"), "only the variant");
    check(collector.audio.size() == 1 && !collector.audio[0].separate && contains(collector.audio[0].reason, "separate audio off"),
        "and the client hears why");
}

void codecGate()
{
    printf("audio codecs\n");
    Server server;
    serveVod(server, 4, 3);
    std::string text = master(kAudioMedia);
    for (size_t at; (at = text.find("mp4a.40.2")) != std::string::npos;)
        text.replace(at, 9, "ec-3");
    server.serve("/master.m3u8", text);
    Collector collector;
    play(server, collector, "/master.m3u8", 10, [](HlsStream& stream) {
        stream.setAudioPlayable([](const std::string& codec) { return codec.compare(0, 4, "mp4a") == 0; });
    });
    check(!server.count("/audio/en/index.m3u8") && collector.alt().empty() && collector.main().size() == 6,
        "a group in a codec that can't play is left out: " + collector.order());
    check(collector.audio.size() == 1 && contains(collector.audio[0].reason, "ec-3, which can't play"), "and the client hears why");
}

void byteRanges()
{
    printf("byte ranges\n");
    Response whole;
    whole.status = 200;
    std::string digits = "0123456789";
    whole.body.assign(digits.begin(), digits.end());
    Response cut = whole;
    cutRange(cut, 2, 3);
    check(std::string(cut.body.begin(), cut.body.end()) == "234", "a whole answer gets cut to the range");
    cut = whole;
    cutRange(cut, 4, 0);
    check(std::string(cut.body.begin(), cut.body.end()) == "456789", "to its end with no length");
    cut = whole;
    cutRange(cut, 8, 5);
    check(cut.status == 416 && cut.body.empty(), "one that comes short fails");
    cut = whole;
    cut.status = 206;
    cutRange(cut, 2, 3);
    check(cut.body.size() == 10, "a 206 is the range already");

    Server server;
    std::string file = "INITmoofAAAAmoofBBBBBB";
    server.serve("/v/all.mp4", file);
    server.serve("/master.m3u8", "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=1000000,RESOLUTION=640x360\nv/index.m3u8\n");
    server.serve("/v/index.m3u8", "#EXTM3U\n#EXT-X-VERSION:6\n#EXT-X-TARGETDURATION:2\n#EXT-X-PLAYLIST-TYPE:VOD\n"
                                  "#EXT-X-MAP:URI=\"all.mp4\",BYTERANGE=\"4@0\"\n"
                                  "#EXTINF:2.0,\n#EXT-X-BYTERANGE:8@4\nall.mp4\n#EXTINF:2.0,\n#EXT-X-BYTERANGE:10\nall.mp4\n#EXT-X-ENDLIST\n");
    Collector collector;
    play(server, collector, "/master.m3u8", 10);
    std::vector<std::string> bodies;
    for (auto& one : collector.got)
        bodies.push_back(one.body);
    check(bodies == std::vector<std::string> { "INIT", "moofAAAA", "moofBBBBBB" }, "the init and segments come from their ranges");
    check(server.ranges() == std::vector<std::string> { "0+4", "4+8", "12+10" }, "asked for as ranges");
}

std::string hex(const uint8_t* bytes, size_t size)
{
    std::string text;
    char two[3];
    for (size_t index = 0; index < size; ++index) {
        snprintf(two, sizeof(two), "%02x", bytes[index]);
        text += two;
    }
    return text;
}

void keys()
{
    printf("AES-128\n");
    std::random_device random;
    std::string key(16, '\0'), other(16, '\0');
    for (auto* bytes : { &key, &other })
        for (auto& byte : *bytes)
            byte = static_cast<char>(random());
    std::string media = "#EXTM3U\n#EXT-X-VERSION:3\n#EXT-X-TARGETDURATION:2\n#EXT-X-MEDIA-SEQUENCE:7\n#EXT-X-PLAYLIST-TYPE:VOD\n"
                        "#EXT-X-KEY:METHOD=AES-128,URI=\"one.key\"\n#EXTINF:2.0,\nv7.ts\n#EXTINF:2.0,\nv8.ts\n"
                        "#EXT-X-KEY:METHOD=AES-128,URI=\"/v/two.key\",IV=0x000102030405060708090a0b0c0d0e0f\n#EXTINF:2.0,\nv9.ts\n"
                        "#EXT-X-KEY:METHOD=NONE\n#EXTINF:2.0,\nv10.ts\n#EXT-X-ENDLIST\n";
    std::string audio = "#EXTM3U\n#EXT-X-VERSION:3\n#EXT-X-TARGETDURATION:4\n#EXT-X-PLAYLIST-TYPE:VOD\n"
                        "#EXT-X-KEY:METHOD=AES-128,URI=\"/v/two.key\"\n#EXTINF:4.0,\na0.ts\n#EXTINF:4.0,\na1.ts\n#EXT-X-ENDLIST\n";
    auto serve = [&](Server& server) {
        server.serve("/master.m3u8", master(kAudioMedia));
        server.serve("/video/720/index.m3u8", media);
        server.serve("/video/720/one.key", key);
        server.serve("/v/two.key", other);
        server.serve("/audio/en/index.m3u8", audio);
        server.encrypt("/video/720/v");
    };
    // The stand-in decrypt notes which key and IV each segment came with and takes off "enc:".
    std::vector<std::string> seen;
    std::mutex seenLock;
    auto decrypt = [&](const uint8_t* bytes, const uint8_t* iv, std::vector<uint8_t>& data, std::string& error) {
        std::string which = hex(bytes, 16) == hex(reinterpret_cast<const uint8_t*>(key.data()), 16) ? "one"
            : hex(bytes, 16) == hex(reinterpret_cast<const uint8_t*>(other.data()), 16)              ? "two"
                                                                                                     : "?";
        {
            std::lock_guard<std::mutex> locker(seenLock);
            seen.push_back(which + " " + hex(iv, 16));
        }
        static const std::string marker = "enc:";
        if (data.size() < marker.size() || !std::equal(marker.begin(), marker.end(), data.begin())) {
            error = "bad padding";
            return false;
        }
        data.erase(data.begin(), data.begin() + marker.size());
        return true;
    };

    {
        Server server;
        serve(server);
        server.encrypt("/");
        Collector collector;
        play(server, collector, "/master.m3u8", 10, [&](HlsStream& stream) { stream.setDecrypt(decrypt); });
        auto video = collector.main();
        check(collector.order() == "v7 a0 v8 v9 a1 v10" && video.size() == 4 && video[0].body == "/video/720/v7.ts",
            "every segment decrypts: " + collector.order());
        check(video.size() == 4 && video[3].body == "enc:/video/720/v10.ts", "but not one after METHOD=NONE");
        check(collector.failureText().empty() && collector.endings == 1, collector.failureText());
        check(seen.size() >= 5 && seen[0] == "one 00000000000000000000000000000007" && seen[2] == "one 00000000000000000000000000000008",
            "the media sequence number is the IV when there's none");
        check(seen.size() >= 5 && seen[1] == "two 00000000000000000000000000000000" && seen[3] == "two 000102030405060708090a0b0c0d0e0f",
            "the IV the tag gives, and the audio's own key");
        check(server.count("/video/720/one.key") == 1 && server.count("/v/two.key") == 1, "each key fetched once, the video's and audio's taking turns");
        bool empty = !collector.keyBodies.empty();
        for (auto size : collector.keyBodies)
            empty = empty && size == 0;
        check(empty, "the client never sees a key's bytes");
    }
    {
        Server server;
        serve(server);
        server.serve("/video/720/one.key", key.substr(0, 15));
        Collector collector;
        play(server, collector, "/master.m3u8", 10, [&](HlsStream& stream) { stream.setDecrypt(decrypt); });
        check(contains(collector.failureText(), "one.key: the key is 15 bytes, not 16"), "a key that isn't 16 bytes fails");
    }
    {
        Server server;
        serve(server);
        server.missing("/video/720/one.key");
        Collector collector;
        play(server, collector, "/master.m3u8", 10, [&](HlsStream& stream) { stream.setDecrypt(decrypt); });
        check(contains(collector.failureText(), "one.key: HTTP 404") && collector.order().empty(), "a key that's a 404 fails");
    }
    {
        Server server;
        serve(server);
        server.encrypt("/nothing");
        Collector collector;
        play(server, collector, "/master.m3u8", 10, [&](HlsStream& stream) { stream.setDecrypt(decrypt); });
        check(contains(collector.failureText(), "v7.ts: the segment didn't decrypt: bad padding"), "a segment that doesn't decrypt fails");
    }
    {
        Server server;
        serve(server);
        Collector collector;
        play(server, collector, "/master.m3u8", 10);
        check(contains(collector.failureText(), "AES-128 segments with AES-128 off"), "with no decrypt, the playlist is refused");
    }
    {
        Server server;
        serve(server);
        std::string sample = media;
        sample.replace(sample.find("METHOD=AES-128"), 14, "METHOD=SAMPLE-AES");
        server.serve("/video/720/index.m3u8", sample);
        Collector collector;
        play(server, collector, "/master.m3u8", 10, [&](HlsStream& stream) { stream.setDecrypt(decrypt); });
        check(contains(collector.failureText(), "SAMPLE-AES segments can't be decrypted"), "SAMPLE-AES is refused");
    }
}

} // namespace

int main()
{
    parsing();
    choosing();
    fmp4Schedule();
    shorterAudio();
    tsSchedule();
    seekStart();
    muxed();
    noGroup();
    languages();
    missingRendition();
    discontinuities();
    audioEndsFirst();
    variantSwitch();
    seekInPlace();
    offSwitch();
    codecGate();
    byteRanges();
    keys();
    liveWindows();
    printf(failures ? "%d failed\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
