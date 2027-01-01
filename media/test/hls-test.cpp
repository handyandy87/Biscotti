// Mac checks for Hls, HlsStream and Throughput, with no network. The playlists come from a folder
// of captures (live and VOD masters and media playlists, each with the request above its #EXTM3U);
// the streams run against a fake server that serves a sliding live window, a master with variants
// past what the decoder keeps up with, and segments whose fetch times say they came at a set rate.
// How HlsStream follows a VOD or an EVENT playlist is FfmpegBackend's, and ffmpeg-backend-test
// checks it.
//   hls-test <captures folder>

#include "DecoderFit.h"
#include "Fetcher.h"
#include "Hls.h"
#include "HlsStream.h"
#include "PixelRate.h"
#include "PrimedFetcher.h"
#include "EdgeWait.h"
#include "Retry.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>

using namespace Media;

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

// A capture's playlist, and the URL it was fetched from.
bool readCapture(const std::string& path, std::string& text, std::string& url)
{
    std::ifstream file(path);
    if (!file)
        return false;
    std::stringstream all;
    all << file.rdbuf();
    std::string whole = all.str();
    size_t get = whole.find("GET ");
    if (get != std::string::npos)
        url = whole.substr(get + 4, whole.find('\n', get) - get - 4);
    size_t start = whole.find("#EXTM3U");
    if (start == std::string::npos)
        return false;
    text = whole.substr(start);
    return true;
}

void parsing(const std::string& folder)
{
    printf("playlists\n");
    std::string text, url, error;
    std::vector<Hls::Variant> variants;
    check(readCapture(folder + "/live-master-no-origin.txt", text, url), "live master capture read");
    check(Hls::isMaster(text) && Hls::parseMaster(text, url, variants, error), "live master parses");
    check(variants.size() == 6, "six variants");
    if (variants.size() == 6) {
        check(variants[0].name == "1080p60" && variants[0].width == 1920 && variants[0].height == 1080, "1080p60 first");
        check(std::fabs(variants[0].frameRate - 60) < 0.01 && variants[0].bandwidth == 8042999, "its frame rate and bandwidth");
        check(variants[2].name == "480p30" && variants[2].frameRate == 30, "480p30 third");
        check(variants[5].audioOnly && variants[5].name == "audio_only", "audio_only last and flagged");
        check(!variants[4].audioOnly && variants[4].height == 160, "160p30 has video");
        check(variants[1].uri.rfind("https://", 0) == 0, "variant URIs absolute");
    }

    check(readCapture(folder + "/vod-master.txt", text, url), "VOD master capture read");
    check(Hls::parseMaster(text, url, variants, error), "VOD master parses");
    bool named = false;
    for (auto& variant : variants)
        named |= variant.name == "480p" && variant.height == 480;
    check(named, "a variant takes its video group's NAME, not its GROUP-ID");

    Hls::MediaPlaylist playlist;
    check(readCapture(folder + "/live-media-720p.txt", text, url), "live media capture read");
    check(!Hls::isMaster(text) && Hls::parseMedia(text, url, playlist, error), "live media parses");
    check(!playlist.ended && playlist.targetDuration == 6 && playlist.firstSequence == 11162, "live: not ended, target 6, sequence 11162");
    check(playlist.segments.size() == 14, "fourteen segments, prefetch lines left out");
    bool durations = !playlist.segments.empty();
    for (auto& segment : playlist.segments)
        durations &= segment.duration == 2 && !segment.init.empty() && !segment.discontinuity;
    check(durations, "every segment 2 s with the init in front");
    check(!playlist.segments.empty() && playlist.segments.back().sequence == 11175, "last segment 11175");

    check(readCapture(folder + "/vod-media-360p.txt", text, url), "VOD media capture read");
    check(Hls::parseMedia(text, url, playlist, error), "VOD media parses");
    check(playlist.ended && playlist.firstSequence == 0, "VOD ended, from 0");
    check(!playlist.segments.empty() && playlist.segments[0].duration == 10, "VOD segments 10 s");
    std::string folderOf = url.substr(0, url.rfind('/') + 1);
    check(!playlist.segments.empty() && playlist.segments[0].uri == folderOf + "0.mp4", "relative segment resolved beside the playlist");
    check(!playlist.segments.empty() && playlist.segments[0].init == folderOf + "init-0.mp4", "relative init resolved too");

    check(Hls::resolve("https://a.example/x/y.m3u8?q=1", "/z.mp4") == "https://a.example/z.mp4", "resolve from the root");
    check(Hls::resolve("https://a.example/x/y.m3u8?q=1", "z.mp4") == "https://a.example/x/z.mp4", "resolve beside, query dropped");
    check(Hls::resolve("https://a.example/x/y.m3u8", "//b.example/z.mp4") == "https://b.example/z.mp4", "resolve scheme-relative");
    check(Hls::resolve("https://a.example/x/y.m3u8", "https://c.example/z") == "https://c.example/z", "absolute stays");
    // A page's playlist can't name a file on the card, wherever the playlist came from.
    for (const char* base : { "https://a.example/x/y.m3u8", "http://a.example/y.m3u8", "data:application/x-mpegurl,x", "blob:https://a.example/1", "" }) {
        for (const char* file : { "file:///vol/external01/a", "FILE:///vol/external01/a", "file://localhost/a", "ftp://a.example/a" })
            check(Hls::resolve(base, file).empty(), "a local or ftp URL from a page's playlist is refused");
    }
    check(Hls::resolve("https://a.example/x/y.m3u8", "HTTPS://c.example/z") == "HTTPS://c.example/z", "the scheme in upper case");
    check(Hls::resolve("file:///sd/y.m3u8", "file:///sd/z.ts") == "file:///sd/z.ts", "a playlist off the card names its own files");
    check(Hls::resolve("file:///sd/y.m3u8", "z.ts") == "file:///sd/z.ts", "and files beside it");
    {
        Hls::MediaPlaylist media;
        std::string error;
        bool read = Hls::parseMedia("#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-KEY:METHOD=AES-128,URI=\"file:///k\"\n#EXT-X-MAP:URI=\"file:///i\"\n#EXTINF:4,\nfile:///s\n#EXT-X-ENDLIST\n",
            "https://a.example/y.m3u8", media, error);
        check(read && media.segments.size() == 1 && media.segments[0].uri.empty() && media.segments[0].init.empty() && media.segments[0].key.uri.empty(),
            "the segment, its key and its init have no local URL");
    }
}

// Serves a master with two variants over a live window of twelve 0.5 s segments that gains one
// every half second, numbered from 89 to 100 at the start. Segment bodies say which variant and
// sequence they are.
class FakeServer final : public Fetcher {
public:
    FakeServer()
        : m_start(std::chrono::steady_clock::now())
    {
    }

    // Serves this master in place of its own two variants, the same each time.
    void setMaster(const std::string& master)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_master = master;
    }

    // From sequence on, each segment comes padded to what its variant's bandwidth fills, 3 Mbit/s
    // for a and 1.3 for b, and its times say it came at bits a second with the first byte after
    // 20 ms, though it comes at once.
    void setRate(uint64_t sequence, double bitsPerSecond)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_rates[sequence] = bitsPerSecond;
    }

    // The next count requests for URLs holding part get status, 0 for no answer at all. With cut, a
    // 200 whose connection dropped partway, with part of a playlist.
    void failNext(const std::string& part, int count, int status, bool cut = false)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_failPart = part;
        m_failCount = count;
        m_failStatus = status;
        m_failCut = cut;
    }

    Response get(const std::string& url, const std::atomic<bool>&) override
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_log.push_back(url);
        Response response;
        if (m_failCount && url.find(m_failPart) != std::string::npos) {
            --m_failCount;
            response.status = m_failStatus;
            response.error = m_failStatus ? "" : "no answer";
            if (m_failCut) {
                response.status = 200;
                response.complete = false;
                response.error = "connection cut";
                std::string part = "#EXTM3U\n";
                response.body.assign(part.begin(), part.end());
            }
            return response;
        }
        response.status = 200;
        std::string body;
        if (url == "https://fake/master.m3u8") {
            // In a different order every other time, the way usher does it.
            std::string high = "#EXT-X-MEDIA:TYPE=VIDEO,GROUP-ID=\"720p60\",NAME=\"720p60\"\n"
                               "#EXT-X-STREAM-INF:BANDWIDTH=3000000,RESOLUTION=1280x720,VIDEO=\"720p60\",FRAME-RATE=60.000\n"
                               "a/media.m3u8\n";
            std::string low = "#EXT-X-MEDIA:TYPE=VIDEO,GROUP-ID=\"480p30\",NAME=\"480p\"\n"
                              "#EXT-X-STREAM-INF:BANDWIDTH=1300000,RESOLUTION=852x480,VIDEO=\"480p30\",FRAME-RATE=30.000\n"
                              "b/media.m3u8\n";
            body = "#EXTM3U\n" + (!m_master.empty() ? m_master : m_masters++ % 2 ? low + high : high + low);
        } else if (url.find("/media.m3u8") != std::string::npos) {
            char variant = url[url.size() - 12];
            body = "#EXTM3U\n#EXT-X-TARGETDURATION:6\n";
            double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - m_start).count();
            uint64_t newest = 100 + static_cast<uint64_t>(seconds / 0.5);
            uint64_t first = newest - 11;
            body += "#EXT-X-MEDIA-SEQUENCE:" + std::to_string(first) + "\n";
            body += std::string("#EXT-X-MAP:URI=\"init-") + variant + ".mp4\"\n";
            for (uint64_t sequence = first; sequence <= newest; ++sequence)
                body += "#EXTINF:0.500,live\nseg-" + std::to_string(sequence) + ".mp4\n";
        } else {
            body = url.substr(url.rfind('/') - 1);
            size_t at = url.find("/seg-");
            auto rate = m_rates.begin();
            if (at != std::string::npos)
                rate = m_rates.upper_bound(std::stoull(url.substr(at + 5)));
            if (rate != m_rates.begin()) {
                double bandwidth = url[at - 1] == 'a' ? 3000000 : 1300000;
                body.resize(static_cast<size_t>(bandwidth * 0.5 / 8), ' ');
                response.firstByte = 0.02;
                response.total = 0.02 + body.size() * 8 / std::prev(rate)->second;
            }
        }
        response.body.assign(body.begin(), body.end());
        return response;
    }

    std::vector<std::string> log()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_log;
    }

private:
    std::chrono::steady_clock::time_point m_start;
    std::mutex m_lock;
    std::vector<std::string> m_log;
    std::string m_failPart;
    int m_failCount { 0 };
    int m_failStatus { 0 };
    bool m_failCut { false };
    unsigned m_masters { 0 };
    std::string m_master;
    std::map<uint64_t, double> m_rates;
};

// Takes chunks as a player would, and plays them away at real time: ahead() is what it holds past
// what the wall clock says it has played.
class Collector final : public HlsStream::Client {
public:
    struct Got {
        bool init;
        std::string body;
        uint64_t sequence;
        double start;
        bool discontinuity;
        int variant;
        bool ad;
        bool adStart;
        Hls::AdCue cue;
        double programTime;
    };

    void variants(const std::vector<Hls::Variant>& list) override
    {
        variantCount = list.size();
        names.clear();
        for (auto& variant : list)
            names += variant.name + " ";
    }
    void filtered(const std::string& line) override
    {
        summary = line;
        ++summaries;
    }
    void listed(const std::string& line) override { detail = line; }
    void chose(const Hls::Variant& variant, const std::string& line) override
    {
        choseName = variant.name;
        choseWhy = line;
    }
    void playlist(bool isLive, double) override { live = isLive; }
    bool chunk(const HlsStream::Chunk& chunk) override
    {
        {
            std::lock_guard<std::mutex> locker(lock);
            got.push_back({ chunk.init, std::string(chunk.data, chunk.data + chunk.size), chunk.sequence, chunk.start, chunk.discontinuity,
                chunk.variant, chunk.ad, chunk.adStart, chunk.cue, chunk.programTime });
            if (!chunk.init)
                held += 0.5;
            if (stream && !chunk.init)
                cushions.push_back(stream->edgeCushion());
            // Past limit, the stream stops.
            if (!chunk.init && limit && ++counted >= limit) {
                done = true;
                return false;
            }
        }
        if (stream && variantOnAd != -2 && chunk.adStart && !variantAsked) {
            variantAsked = true;
            stream->setVariant(variantOnAd);
        }
        return true;
    }
    double ahead() override
    {
        std::lock_guard<std::mutex> locker(lock);
        if (fixedAhead >= 0)
            return fixedAhead;
        double played = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        return held - played;
    }
    void failed(int status, const std::string&, const std::string&, const std::string& message) override
    {
        std::lock_guard<std::mutex> locker(lock);
        failure = std::to_string(status) + " " + message;
    }
    void ended() override { done = true; }
    void picked(const Hls::Variant& variant, double) override { picks += variant.name + " "; }
    void gap(uint64_t sequence, double, bool) override
    {
        std::lock_guard<std::mutex> locker(lock);
        gaps += std::to_string(sequence) + " ";
    }
    void reconnecting(bool on, double) override
    {
        std::lock_guard<std::mutex> locker(lock);
        reconnects += on ? "on " : "off ";
    }
    void liveStarted(int segments, const std::string& why) override
    {
        std::lock_guard<std::mutex> locker(lock);
        startedBack = segments;
        startedWhy = why;
    }
    void retrying(HlsStream::Fetch what, int failed, double wait, double ahead, bool linkBack) override
    {
        std::lock_guard<std::mutex> locker(lock);
        retries.push_back(retryNote(HlsStream::name(what), failed, wait, ahead, linkBack));
    }

    std::mutex lock;
    std::vector<Got> got;
    size_t variantCount { 0 };
    std::string names;
    std::string summary;
    int summaries { 0 };
    std::string detail;
    std::string choseName;
    std::string choseWhy;
    bool live { false };
    double held { 0 };
    // Media segments the stream hands before it stops, 0 for no end, and how many it has.
    size_t limit { 0 };
    size_t counted { 0 };
    std::chrono::steady_clock::time_point start { std::chrono::steady_clock::now() };
    std::string failure;
    std::atomic<bool> done { false };
    std::string picks;
    std::string gaps;
    // "on " and "off " for each reconnecting() call, and what liveStarted() said.
    std::string reconnects;
    int startedBack { 0 };
    std::string startedWhy;
    // What ahead() says in place of the real time's, when 0 or more.
    double fixedAhead { -1 };
    // Each retry's log line.
    std::vector<std::string> retries;
    std::vector<std::string> retryNotes()
    {
        std::lock_guard<std::mutex> locker(lock);
        return retries;
    }
    // What failed() got, empty for no failure, read under the lock the stream's thread writes it with.
    std::string failureText()
    {
        std::lock_guard<std::mutex> locker(lock);
        return failure;
    }
    // Media segments handed so far.
    size_t segments()
    {
        std::lock_guard<std::mutex> locker(lock);
        return std::count_if(got.begin(), got.end(), [](const Got& chunk) { return !chunk.init; });
    }
    // With stream set, the first ad's first segment asks it for variantOnAd, the way the quality
    // menu would. -2 for no ask.
    HlsStream* stream { nullptr };
    // With stream set, what its edgeCushion() said as each media segment came.
    std::vector<double> cushions;
    int variantOnAd { -2 };
    bool variantAsked { false };
};

void liveStream()
{
    printf("live stream\n");
    FakeServer server;
    Collector collector;
    HlsStream stream(server, collector, 3, 720);
    stream.start("https://fake/master.m3u8", 0, -1);
    std::this_thread::sleep_for(std::chrono::milliseconds(2600));
    stream.setVariant(1);
    std::this_thread::sleep_for(std::chrono::milliseconds(2600));
    stream.stop();

    check(collector.failureText().empty(), "no failure");
    check(collector.variantCount == 2 && collector.live, "two variants, live");
    // Held media never runs far past the limit.
    check(collector.ahead() < 3 + 0.5 + 0.25, "fetching stopped near three seconds ahead");
    std::lock_guard<std::mutex> locker(collector.lock);
    auto& got = collector.got;
    check(got.size() > 4 && got[0].init && got[0].body == "a/init-a.mp4", "720p60's init first, picked under 720 lines");
    check(got.size() > 1 && got[1].sequence == 100 - 11 + 12 - 3 && got[1].discontinuity, "starts three segments back from the end");
    bool inOrder = true;
    bool switched = false;
    uint64_t last = 0;
    for (size_t index = 1; index < got.size(); ++index) {
        auto& chunk = got[index];
        if (chunk.init) {
            switched |= chunk.body == "b/init-b.mp4" && chunk.variant == 1;
            continue;
        }
        if (last && chunk.sequence != last + 1)
            inOrder = false;
        if (chunk.body != std::string(chunk.variant ? "b" : "a") + "/seg-" + std::to_string(chunk.sequence) + ".mp4")
            inOrder = false;
        last = chunk.sequence;
    }
    check(inOrder, "every segment once, in order, from its own variant");
    check(switched, "the switch brought 480p's init in");
    check(!got.empty() && got.back().variant == 1 && !got.back().init, "segments after the switch from 480p");
    printf("  %zu chunks, last sequence %llu\n", got.size(), static_cast<unsigned long long>(last));
}

void failingMaster()
{
    printf("failing master\n");
    auto masters = [](FakeServer& server) {
        auto log = server.log();
        return std::count(log.begin(), log.end(), std::string("https://fake/master.m3u8"));
    };
    {
        FakeServer server;
        server.failNext("master", 2, 0);
        Collector collector;
        HlsStream stream(server, collector, 100, 720);
        stream.start("https://fake/master.m3u8", 0, -1);
        for (int wait = 0; wait < 50 && !collector.segments(); ++wait)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        stream.stop();
        check(collector.segments() && collector.failureText().empty(), "no answer twice, then it plays");
        check(masters(server) == 3, "three tries at the master");
    }
    {
        FakeServer server;
        server.failNext("master", 1, 404);
        Collector collector;
        HlsStream stream(server, collector, 100, 720);
        stream.start("https://fake/master.m3u8", 0, -1);
        for (int wait = 0; wait < 20 && collector.failureText().empty(); ++wait)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        stream.stop();
        check(collector.failureText() == "404 HTTP 404", "a 404 gets reported");
        check(masters(server) == 1, "and isn't tried again");
    }
    {
        FakeServer server;
        server.failNext("master", 1, 429);
        Collector collector;
        HlsStream stream(server, collector, 100, 720);
        stream.start("https://fake/master.m3u8", 0, -1);
        for (int wait = 0; wait < 50 && !collector.segments() && collector.failureText().empty(); ++wait)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        stream.stop();
        check(collector.segments() && collector.failureText().empty(), "a 429 once, then it plays");
        check(masters(server) == 2, "two tries at the master");
    }
}

// Nothing answers the master three times, and the link check after the last try says whether it
// gets one more.
void linkRetries()
{
    printf("link retries\n");
    auto masters = [](FakeServer& server) {
        auto log = server.log();
        return std::count(log.begin(), log.end(), std::string("https://fake/master.m3u8"));
    };
    {
        FakeServer server;
        server.failNext("master", 3, 0);
        int checks = 0;
        setLinkCheck([&] {
            ++checks;
            return Link::Back;
        });
        Collector collector;
        HlsStream stream(server, collector, 100, 720);
        stream.start("https://fake/master.m3u8", 0, -1);
        for (int wait = 0; wait < 50 && !collector.segments(); ++wait)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        stream.stop();
        setLinkCheck(nullptr);
        check(collector.segments() && collector.failureText().empty(), "no answer three times and the link comes back, then it plays");
        check(masters(server) == 4 && checks == 1, "one link check and one more try");
        auto notes = collector.retryNotes();
        check(notes.size() == 3 && notes[2] == "playlist once more, the network link came back", "the retry lines say so");
    }
    {
        FakeServer server;
        server.failNext("master", 4, 0);
        int checks = 0;
        setLinkCheck([&] {
            ++checks;
            return Link::Down;
        });
        Collector collector;
        HlsStream stream(server, collector, 100, 720);
        stream.start("https://fake/master.m3u8", 0, -1);
        for (int wait = 0; wait < 30 && collector.failureText().empty(); ++wait)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        stream.stop();
        setLinkCheck(nullptr);
        check(!collector.failureText().empty() && masters(server) == 3 && checks == 1, "a link still down ends it after three tries");
    }
}

// retryWait's steps on their own, the 5 s one included.
void retryRule()
{
    printf("retry rule\n");
    check(retryWait(1, 3, 10) == 0.5 && retryWait(2, 3, 10) == 2 && retryWait(3, 3, 10) == 5 && retryWait(4, 3, 10) < 0,
        "10 s buffered: 0.5, 2 and 5 s, four tries");
    check(retryWait(1, 3, 0) == 0.5 && retryWait(2, 3, 0) == 0.5 && retryWait(3, 3, 0) < 0, "nothing buffered: 0.5 s twice, three tries");
    check(retryWait(2, 3, 3) == 2 && retryWait(3, 3, 1) < 0, "the 5 s wait needs 5 s buffered");
    check(retryWait(1, 2, 0) == 0.5 && retryWait(2, 2, 0) < 0, "a live reload with nothing buffered keeps its two tries");
    check(checkLink() == Link::Up, "with no link check the link counts as up");
}

// A master that comes back 200 but cut short is tried again, and the stream plays.
void cutRetries()
{
    printf("cut retries\n");
    FakeServer server;
    server.failNext("master", 1, 0, true);
    Collector collector;
    HlsStream stream(server, collector, 100, 720);
    stream.start("https://fake/master.m3u8", 0, -1);
    for (int wait = 0; wait < 50 && !collector.segments(); ++wait)
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    stream.stop();
    auto log = server.log();
    check(collector.segments() && collector.failureText().empty(), "a cut 200 is tried again, then it plays");
    check(std::count(log.begin(), log.end(), std::string("https://fake/master.m3u8")) == 2 && collector.retryNotes().size() == 1,
        "one more try of the master");
}

// A segment that nothing answers waits 0.5 s and then 2 s with seconds buffered, and 0.5 s twice
// with none.
void segmentBackoff()
{
    printf("segment backoff\n");
    for (double ahead : { 10.0, 0.0 }) {
        FakeServer server;
        server.failNext("seg-", 2, 0);
        Collector collector;
        collector.fixedAhead = ahead;
        HlsStream stream(server, collector, 100, 720);
        stream.start("https://fake/master.m3u8", 0, -1);
        for (int wait = 0; wait < 60 && collector.segments() < 2; ++wait)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        stream.stop();
        auto notes = collector.retryNotes();
        if (ahead > 0)
            check(notes.size() == 2 && notes[0] == "segment try 2 in 0.5 s, 10.0 s buffered" && notes[1] == "segment try 3 in 2.0 s, 10.0 s buffered",
                "10 s buffered: 0.5 s, then 2 s");
        else
            check(notes.size() == 2 && notes[0] == "segment try 2 in 0.5 s, 0.0 s buffered" && notes[1] == "segment try 3 in 0.5 s, 0.0 s buffered",
                "nothing buffered: 0.5 s twice");
        check(collector.failureText().empty() && collector.segments() >= 2, "and the segment comes on its third try");
    }
}

// FakeServer behind getLimited, which keeps the limits each kind of fetch asks for and answers
// the next segments the way CurlFetcher answers one cut short: 200, not complete and an error.
class LimitedServer final : public Fetcher {
public:
    FakeServer server;

    // Timeout: out of time, no body. Reset: the start of its body and a reset error, the way a
    // connection dropped partway through answers. Over: past the size limit, no body.
    enum class Cut { Timeout, Reset, Over };

    // With a status other than 200, a segment answers that and nothing else.
    void cutSegments(int count, Cut how = Cut::Timeout, int status = 200)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_cut = count;
        m_how = how;
        m_status = status;
    }
    // "playlist", "init" or "segment", with nothing for a kind never asked for.
    Limits limits(const std::string& kind)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_limits[kind];
    }

    Response get(const std::string& url, const std::atomic<bool>& stop) override { return server.get(url, stop); }
    Response getLimited(const std::string& url, const Limits& limits, const std::atomic<bool>& stop) override
    {
        {
            std::lock_guard<std::mutex> locker(m_lock);
            bool segment = url.find("/seg-") != std::string::npos;
            m_limits[segment ? "segment" : url.find("/init-") != std::string::npos ? "init" : "playlist"] = limits;
            if (segment && m_cut) {
                --m_cut;
                Response response;
                if (m_status == 200) {
                    response.complete = false;
                    if (m_how == Cut::Reset) {
                        response = server.get(url, stop);
                        response.complete = false;
                        response.body.resize(response.body.size() / 2);
                        response.error = "Recv failure: Connection reset by peer";
                    } else if (m_how == Cut::Over) {
                        response.overLimit = true;
                        response.error = "body over the limit";
                    } else
                        response.error = "Operation timed out after 300000 milliseconds with 0 bytes received";
                }
                response.status = m_status;
                return response;
            }
        }
        return server.get(url, stop);
    }

private:
    std::mutex m_lock;
    int m_cut { 0 };
    Cut m_how { Cut::Timeout };
    int m_status { 200 };
    std::map<std::string, Limits> m_limits;
};

// Each kind of fetch goes out with its size and time limits, and a segment out of time is tried
// again like one nothing answered.
void fetchLimits()
{
    printf("fetch limits\n");
    LimitedServer limited;
    limited.cutSegments(1);
    Collector collector;
    collector.fixedAhead = 10;
    HlsStream stream(limited, collector, 100, 720);
    stream.start("https://fake/master.m3u8", 0, -1);
    for (int wait = 0; wait < 60 && collector.segments() < 2; ++wait)
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    stream.stop();
    Limits playlist = limited.limits("playlist");
    Limits init = limited.limits("init");
    Limits segment = limited.limits("segment");
    check(playlist.maxBody == 16 * 1024 * 1024 && playlist.totalSeconds == 60, "a playlist takes in 16 MiB in 60 s at most");
    check(init.maxBody == 16 * 1024 * 1024 && init.totalSeconds == 60, "an init segment takes in 16 MiB in 60 s at most");
    check(segment.maxBody == 64 * 1024 * 1024 && segment.totalSeconds == 300, "a segment takes in 64 MiB in 300 s at most");
    auto notes = collector.retryNotes();
    check(!notes.empty() && notes[0] == "segment try 2 in 0.5 s, 10.0 s buffered", "a segment out of time is tried again");
    check(collector.failureText().empty() && collector.segments() >= 2, "and comes on its next try");
}

// A live segment past its size limit answers the same each time, so it's skipped, not fetched again.
void overLimit()
{
    printf("over the limit\n");
    LimitedServer limited;
    limited.cutSegments(1, LimitedServer::Cut::Over);
    Collector collector;
    collector.fixedAhead = 10;
    HlsStream stream(limited, collector, 100, 720);
    stream.start("https://fake/master.m3u8", 0, -1);
    for (int wait = 0; wait < 60 && collector.segments() < 2; ++wait)
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    stream.stop();
    check(collector.retryNotes().empty(), "a segment over the limit isn't tried again");
    check(collector.failureText().empty() && collector.segments() >= 2, "it's skipped and the next one comes");
}

// A segment whose 200 came with half its body and a reset is tried again, not played cut short.
void cutTransfer()
{
    printf("cut transfer\n");
    LimitedServer limited;
    limited.cutSegments(1, LimitedServer::Cut::Reset);
    Collector collector;
    collector.fixedAhead = 10;
    HlsStream stream(limited, collector, 100, 720);
    stream.start("https://fake/master.m3u8", 0, -1);
    for (int wait = 0; wait < 60 && collector.segments() < 2; ++wait)
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    stream.stop();
    auto notes = collector.retryNotes();
    check(!notes.empty() && notes[0] == "segment try 2 in 0.5 s, 10.0 s buffered", "a segment reset partway through is tried again");
    check(collector.failureText().empty() && collector.segments() >= 2, "and comes on its next try");
}

// A master with no video names asked again maps each variant to its own new URL, and a name only
// one variant has still matches whatever else changed.
void variantRenewal()
{
    printf("variant renewal\n");
    auto master = [](const std::string& sig) {
        return "#EXTM3U\n"
               "#EXT-X-STREAM-INF:BANDWIDTH=5000000,RESOLUTION=1920x1080,CODECS=\"avc1.640028,mp4a.40.2\"\nhigh.m3u8?sig=" + sig + "\n"
               "#EXT-X-STREAM-INF:BANDWIDTH=1200000,RESOLUTION=854x480,CODECS=\"avc1.4d401f,mp4a.40.2\"\nlow.m3u8?sig=" + sig + "\n";
    };
    std::vector<Hls::Variant> old, fresh;
    std::string error;
    check(Hls::parseMaster(master("a"), "https://host/master.m3u8", old, error), "the first master parses");
    check(Hls::parseMaster(master("b"), "https://host/master.m3u8", fresh, error), "and the one asked for again");
    check(old.size() == 2 && old[1].name.empty(), "two unnamed variants");
    check(Hls::sameVariant(old[0], fresh) == 0 && Hls::sameVariant(old[1], fresh) == 1, "each unnamed variant maps to its own");
    std::vector<Hls::Variant> twins { fresh[1], fresh[1] };
    check(Hls::sameVariant(old[1], twins) == -1, "two that look the same match neither");
    Hls::Variant named = old[1];
    named.name = "480p";
    Hls::Variant renamed = fresh[1];
    renamed.name = "480p";
    renamed.bandwidth = 1300000;
    std::vector<Hls::Variant> namedFresh { fresh[0], renamed };
    check(Hls::sameVariant(named, namedFresh) == 1, "a name only one has matches it");
}

// FakeServer's stream behind a redirect: the master is asked for at /play.m3u8 and answers from
// /streams/ch/master.m3u8, whose relative references only answer under /streams/ch/.
class MovedServer final : public Fetcher {
public:
    Response get(const std::string& url, const std::atomic<bool>& stop) override
    {
        const std::string moved = "https://fake/streams/ch/";
        Response response;
        if (url == "https://fake/play.m3u8") {
            response = m_server.get("https://fake/master.m3u8", stop);
            response.url = moved + "master.m3u8";
        } else if (url.rfind(moved, 0) == 0)
            response = m_server.get("https://fake/" + url.substr(moved.size()), stop);
        else
            response.status = 404;
        return response;
    }

private:
    FakeServer m_server;
};

// A master that came through a redirect has its relative references resolved against where it
// answered from.
void redirectedMaster()
{
    printf("redirected master\n");
    MovedServer server;
    Collector collector;
    collector.fixedAhead = 10;
    HlsStream stream(server, collector, 100, 720);
    stream.start("https://fake/play.m3u8", 0, -1);
    for (int wait = 0; wait < 60 && collector.segments() < 2 && collector.failureText().empty(); ++wait)
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    stream.stop();
    check(collector.failureText().empty() && collector.segments() >= 2, "its media playlist and segments load");
}

// A segment the server answers 429 for is tried again like a 5xx.
void tooManyRequests()
{
    printf("too many requests\n");
    LimitedServer limited;
    limited.cutSegments(1, LimitedServer::Cut::Timeout, 429);
    Collector collector;
    collector.fixedAhead = 10;
    HlsStream stream(limited, collector, 100, 720);
    stream.start("https://fake/master.m3u8", 0, -1);
    for (int wait = 0; wait < 60 && collector.segments() < 2; ++wait)
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    stream.stop();
    auto notes = collector.retryNotes();
    check(!notes.empty() && notes[0] == "segment try 2 in 0.5 s, 10.0 s buffered", "a segment answered 429 is tried again");
    check(collector.failureText().empty() && collector.segments() >= 2, "and comes on its next try");
}

// A live window of 0.5 s segments first to last, their URLs signed with sig the way Twitch signs
// them again on each load, and two prefetch lines after them. A discontinuity goes in front of
// segment discontinuityAt, and with init an init segment in front of them all.
std::string window(uint64_t first, uint64_t last, const std::string& sig, uint64_t discontinuityAt = 0, bool init = false)
{
    std::string text = "#EXTM3U\n#EXT-X-VERSION:6\n#EXT-X-TARGETDURATION:6\n#EXT-X-MEDIA-SEQUENCE:" + std::to_string(first) + "\n"
        + "#EXT-X-TWITCH-ELAPSED-SECS:1234.000\n#EXT-X-SOMETHING-NEW:A=1\n";
    if (init)
        text += "#EXT-X-MAP:URI=\"init.mp4?sig=" + sig + "\"\n";
    for (uint64_t sequence = first; sequence <= last; ++sequence) {
        if (sequence == discontinuityAt)
            text += "#EXT-X-DISCONTINUITY\n";
        text += "#EXT-X-PROGRAM-DATE-TIME:2026-09-29T10:00:00.000Z\n#EXTINF:0.500,live\n";
        text += "seg-" + std::to_string(sequence) + ".ts?sig=" + sig + "\n";
    }
    for (uint64_t sequence = last + 1; sequence <= last + 2; ++sequence)
        text += "#EXT-X-TWITCH-PREFETCH:https://live/prefetch-" + std::to_string(sequence) + ".ts?sig=" + sig + "\n";
    return text;
}

// A live stream the test scripts. The master answers from a list, and each load of the media
// playlist takes the next answer from another, the last of each repeating. Status 0 is a reset
// connection, kCut a 200 that stalled after its headers the way CurlFetcher answers one: 200,
// not complete, an error and no body. A segment's body is its URL's path, or with files() the file its URL names in that
// folder. Every request goes in the log with its time.
class ScriptedServer final : public Fetcher {
public:
    void files(const std::string& folder)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_folder = folder;
    }
    static constexpr int kCut = -1;

    // The next count requests for segments whose URL holds part get no answer, or with cut a 200
    // that stalled after its headers.
    void failSegments(const std::string& part, int count, bool cut = false)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_failPart = part;
        m_failCount = count;
        m_failCut = cut;
    }
    // Each segment's times say it took seconds to come, the first byte after 20 ms.
    void segmentTime(double seconds)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_segmentTime = seconds;
    }

    struct Answer {
        int status;
        std::string body;
    };
    struct Request {
        std::string url;
        double at;
    };

    void master(int status, const std::string& body)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_masters.push_back({ status, body });
    }
    void media(int status, const std::string& body)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_medias.push_back({ status, body });
    }
    // Answers for playlists under audio/, which take the media answers while none is set.
    void audio(int status, const std::string& body)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_audios.push_back({ status, body });
    }

    Response get(const std::string& url, const std::atomic<bool>&) override
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_log.push_back({ url, std::chrono::duration<double>(std::chrono::steady_clock::now() - m_start).count() });
        Response response;
        std::string body;
        if (url.find(".m3u8") != std::string::npos) {
            bool audio = !m_audios.empty() && url.find("/audio/") != std::string::npos;
            auto& answers = url.find("master") != std::string::npos ? m_masters : audio ? m_audios : m_medias;
            Answer answer = answers.front();
            if (answers.size() > 1)
                answers.erase(answers.begin());
            response.status = answer.status;
            response.error = answer.status ? "" : "Connection reset by peer";
            body = answer.body;
            if (answer.status == kCut)
                cut(response, body);
        } else if (m_failCount && url.find(m_failPart) != std::string::npos) {
            --m_failCount;
            response.error = "no answer";
            if (m_failCut)
                cut(response, body);
        } else {
            response.status = 200;
            body = url.substr(url.find('/', 8), url.find('?') - url.find('/', 8));
            if (!m_folder.empty()) {
                std::ifstream file(m_folder + body.substr(body.rfind('/')), std::ios::binary);
                std::stringstream all;
                all << file.rdbuf();
                body = all.str();
                response.status = file ? 200 : 404;
            }
            if (m_segmentTime > 0) {
                response.firstByte = 0.02;
                response.total = m_segmentTime;
            }
        }
        response.body.assign(body.begin(), body.end());
        return response;
    }

    std::vector<Request> log()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_log;
    }
    // Requests for URLs holding part.
    size_t count(const std::string& part)
    {
        auto all = log();
        return std::count_if(all.begin(), all.end(), [&](const Request& request) { return request.url.find(part) != std::string::npos; });
    }

private:
    static void cut(Response& response, std::string& body)
    {
        response.status = 200;
        response.complete = false;
        response.error = "Operation too slow. Less than 1 bytes/sec transferred the last 5 seconds";
        body.clear();
    }

    std::mutex m_lock;
    std::chrono::steady_clock::time_point m_start { std::chrono::steady_clock::now() };
    std::vector<Answer> m_masters;
    std::vector<Answer> m_medias;
    std::vector<Answer> m_audios;
    std::vector<Request> m_log;
    std::string m_folder;
    double m_segmentTime { 0 };
    std::string m_failPart;
    int m_failCount { 0 };
    bool m_failCut { false };
};

std::string liveMaster(const std::string& sig)
{
    return "#EXTM3U\n#EXT-X-MEDIA:TYPE=VIDEO,GROUP-ID=\"720p60\",NAME=\"720p60\"\n"
           "#EXT-X-STREAM-INF:BANDWIDTH=3000000,RESOLUTION=1280x720,VIDEO=\"720p60\",FRAME-RATE=60.000\n"
           "a/media.m3u8?sig="
        + sig + "\n";
}

// Plays the scripted stream until it ends, fails, seconds pass or it hands the segment numbered
// until. Returns the sequences it handed, a D after each that came flagged as a discontinuity.
// setup, when there is one, gets the stream before it starts.
std::string playScripted(ScriptedServer& server, Collector& collector, double seconds, uint64_t until = UINT64_MAX,
    const std::function<void(HlsStream&)>& setup = nullptr)
{
    HlsStream stream(server, collector, 100, 720);
    collector.stream = &stream;
    if (setup)
        setup(stream);
    auto reached = [&] {
        std::lock_guard<std::mutex> locker(collector.lock);
        return !collector.got.empty() && !collector.got.back().init && collector.got.back().sequence == until;
    };
    stream.start("https://live/master.m3u8", 0, -1);
    for (int wait = 0; wait < seconds * 20 && !collector.done && collector.failureText().empty() && !reached(); ++wait)
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    stream.stop();
    collector.stream = nullptr;
    std::string played;
    std::lock_guard<std::mutex> locker(collector.lock);
    for (auto& chunk : collector.got) {
        if (!chunk.init)
            played += std::to_string(chunk.sequence) + (chunk.discontinuity ? "D " : " ");
    }
    return played;
}

void segmentStrings()
{
    const std::string uri(64 * 1024, 'a');
    std::string map = "#EXT-X-MAP:URI=\"" + uri + "\"\n";
    std::string key = "#EXT-X-KEY:METHOD=AES-128,URI=\"" + uri + "\"\n";
    for (auto& tags : { map, key, key + "#EXT-X-MAP:URI=\"init\"\n#EXT-X-KEY:METHOD=NONE\n" }) {
        Hls::MediaPlaylist playlist;
        std::string error;
        std::string text = "#EXTM3U\n" + tags + "#EXTINF:1,\na\n";
        check(Hls::parseMedia(text, "https://live/list", playlist, error), "a long URI fits on one segment");
        for (int i = 0; i < 512; ++i)
            text += "#EXTINF:1,\nb\n";
        check(!Hls::parseMedia(text, "https://live/list", playlist, error) && !error.empty(),
            "the playlist is refused when copies of the map or key pass the string limit");
    }
}

void invalidDurations()
{
    for (std::string value : { "nan", "inf", "-inf", "-1", "1e999", "" }) {
        Hls::MediaPlaylist playlist;
        std::string error;
        std::string text = "#EXTM3U\n#EXT-X-TARGETDURATION:" + value + "\na.ts\n#EXT-X-TARGETDURATION:2\n#EXTINF:" + value + ",\nb.ts\n";
        check(Hls::parseMedia(text, "https://live/list", playlist, error) && playlist.segments.size() == 2
                && playlist.segments[0].duration == 0 && playlist.segments[1].duration == 2,
            "an invalid target is missing and an invalid EXTINF takes the target");
    }
    for (bool event : { false, true }) {
        ScriptedServer server;
        server.master(200, liveMaster("m1"));
        std::string text = "#EXTM3U\n";
        if (event)
            text += "#EXT-X-PLAYLIST-TYPE:EVENT\n";
        text += "#EXT-X-TARGETDURATION:inf\n#EXTINF:nan,\na.ts\n";
        server.media(200, text);
        server.media(200, text + "#EXTINF:1,\nb.ts\n");
        Collector collector;
        playScripted(server, collector, 3, 1);
        std::vector<double> times;
        for (auto& request : server.log()) {
            if (request.url.find("media.m3u8") != std::string::npos)
                times.push_back(request.at);
        }
        check(times.size() >= 2 && times[1] - times[0] >= 0.45 && times[1] - times[0] < 3,
            event ? "EVENT waits before reloading and resumes" : "live waits before reloading and resumes");
    }
}

void liveTags()
{
    printf("live tags\n");
    Hls::MediaPlaylist playlist;
    std::string error;
    check(Hls::parseMedia(window(100, 111, "x", 105), "https://live/a/media.m3u8", playlist, error), "a live window parses");
    check(playlist.segments.size() == 12 && playlist.segments.back().sequence == 111, "twelve segments, prefetch lines and unknown tags left out");
    bool marked = playlist.segments.size() == 12;
    for (auto& segment : playlist.segments)
        marked = marked && segment.discontinuity == (segment.sequence == 105) && segment.uri.find("prefetch") == std::string::npos;
    check(marked, "only 105 marked as a discontinuity");
}

// A stitched ad's DATERANGE the way Twitch sends one, the values that could identify anything
// replaced. extra goes in front of the fields the parser keeps.
std::string stitchedAd(const std::string& id, const std::string& start, const std::string& duration, const std::string& roll,
    int position, int length, const std::string& extra = "")
{
    return "#EXT-X-DATERANGE:ID=\"" + id + "\",CLASS=\"twitch-stitched-ad\",START-DATE=\"" + start + "\",DURATION=" + duration + ","
        + extra + "X-TV-TWITCH-AD-POD-LENGTH=\"" + std::to_string(length) + "\",X-TV-TWITCH-AD-POD-POSITION=\""
        + std::to_string(position) + "\",X-TV-TWITCH-AD-CREATIVE-ID=\"1000000000001\",X-TV-TWITCH-AD-CLICK-TRACKING-URL=\"[redacted]\","
        "X-TV-TWITCH-AD-URL=\"[redacted]\",X-TV-TWITCH-AD-RADS-TKN=\"[redacted]\",X-TV-TWITCH-AD-AD-SESSION-ID=\"[redacted]\","
        "X-TV-TWITCH-AD-ROLL-TYPE=\"" + roll + "\"\n";
}

std::string segmentLines(double time, const std::string& duration, const std::string& title, uint64_t sequence)
{
    char date[32];
    time_t whole = static_cast<time_t>(time);
    strftime(date, sizeof date, "%Y-%m-%dT%H:%M:%S", gmtime(&whole));
    char line[160];
    snprintf(line, sizeof line, "#EXT-X-PROGRAM-DATE-TIME:%s.%03dZ\n#EXTINF:%s,%s\nseg-%llu.ts\n", date,
        static_cast<int>(std::lround((time - whole) * 1000)), duration.c_str(), title.c_str(), static_cast<unsigned long long>(sequence));
    return line;
}

bool near(double a, double b)
{
    return std::fabs(a - b) < 0.0005;
}

void adTags()
{
    printf("ad tags\n");
    check(near(Hls::parseDate("2026-09-29T16:23:10.638Z"), 1790698990.638), "a program date in Unix seconds");
    check(Hls::parseDate("1970-01-01T00:00:00Z") == 0 && near(Hls::parseDate("2000-02-29T12:00:00.5Z"), 951825600.5), "without milliseconds, and a leap day");
    check(Hls::parseDate("2026-09-29 16:23:10Z") < 0 && Hls::parseDate("") < 0 && Hls::parseDate("2026-09-29T16:23:10.638Zx") < 0,
        "anything but a date and time isn't one");

    // A pre-roll: the session counts from 0, starts at the front, 15 ad segments and a short one,
    // then live with the broadcast's own number.
    double start = 1790698990.638;
    std::string text = "#EXTM3U\n#EXT-X-VERSION:3\n#EXT-X-TARGETDURATION:5\n#EXT-X-MEDIA-SEQUENCE:0\n"
                       "#EXT-X-TWITCH-ELAPSED-SECS:10476.316\n#EXT-X-START:TIME-OFFSET=0.000\n"
                       "#EXT-X-DATERANGE:ID=\"playlist-session-1\",CLASS=\"twitch-session\",START-DATE=\"2026-09-29T16:23:15.847Z\",END-ON-NEXT=YES,X-TV-TWITCH-SESSIONID=\"[redacted]\"\n"
        + stitchedAd("stitched-ad-1-30235000000", "2026-09-29T16:23:10.638Z", "30.235", "PREROLL", 0, 1)
        + "#EXT-X-DATERANGE:ID=\"source-1\",CLASS=\"twitch-stream-source\",START-DATE=\"2026-09-29T16:23:10.638Z\",END-ON-NEXT=YES,X-TV-TWITCH-STREAM-SOURCE=\"Amazon|1000000000001\"\n"
          "#EXT-X-DISCONTINUITY\n";
    for (int index = 0; index < 15; ++index)
        text += segmentLines(start + index * 2, "2.000", "Amazon|1000000000001", index);
    text += segmentLines(start + 30, "0.235", "Amazon|1000000000001", 15);
    text += "#EXT-X-DATERANGE:ID=\"source-2\",CLASS=\"twitch-stream-source\",START-DATE=\"2026-09-29T16:23:40.873Z\",END-ON-NEXT=YES,X-TV-TWITCH-STREAM-SOURCE=\"live\"\n"
            "#EXT-X-DISCONTINUITY\n#EXT-X-TWITCH-LIVE-SEQUENCE:5269\n";
    for (int index = 16; index < 19; ++index)
        text += segmentLines(start + 30.235 + (index - 16) * 2, "2.000", "live", index);
    text += "#EXT-X-TWITCH-PREFETCH:https://live/prefetch-19.ts\n";
    Hls::MediaPlaylist playlist;
    std::string error;
    check(Hls::parseMedia(text, "https://live/a/media.m3u8", playlist, error), "a pre-roll parses");
    check(playlist.firstSequence == 0 && playlist.startOffset == 0 && playlist.liveSequence == 5269, "from 0, EXT-X-START at 0, live sequence 5269");
    check(playlist.cues.size() == 1, "one cue");
    if (playlist.cues.size() == 1) {
        auto& cue = playlist.cues[0];
        check(cue.id == "stitched-ad-1-30235000000" && near(cue.start, start) && near(cue.duration, 30.235), "its id, start and duration");
        check(cue.rollType == "PREROLL" && cue.podPosition == 0 && cue.podLength == 1 && cue.creative == "1000000000001", "roll type, pod and creative");
    }
    bool flagged = playlist.segments.size() == 19;
    for (auto& segment : playlist.segments) {
        bool ad = segment.sequence < 16;
        flagged = flagged && segment.ad == ad && segment.cue == (ad ? 0 : -1);
    }
    check(flagged, "0 to 15 ads in the cue, the short one too; 16 on live");
    check(playlist.segments.size() == 19 && near(playlist.segments[15].duration, 0.235) && near(playlist.segments[16].programTime, start + 30.235),
        "the short last segment, and live starting where the ad ends");
    check(playlist.segments.size() == 19 && playlist.segments[0].discontinuity && playlist.segments[16].discontinuity && !playlist.segments[15].discontinuity,
        "discontinuities into and out of the ad");

    // A mid-roll pod of two: the sequence stays at the first ad while the window grows, and the
    // second ad's cue only comes after its segments.
    start = 1790700000.018;
    text = "#EXTM3U\n#EXT-X-TARGETDURATION:5\n#EXT-X-MEDIA-SEQUENCE:3824\n"
        + stitchedAd("stitched-ad-2-30235000000", "2026-09-29T16:40:00.018Z", "30.235", "MIDROLL", 0, 2) + "#EXT-X-DISCONTINUITY\n";
    for (int index = 0; index < 3; ++index)
        text += segmentLines(start + index * 2, "2.000", "Amazon|1000000000001", 3824 + index);
    text += segmentLines(start + 30, "0.235", "Amazon|1000000000001", 3827);
    text += "#EXT-X-DISCONTINUITY\n";
    text += segmentLines(start + 30.235, "2.000", "Amazon|1000000000001", 3828);
    text += stitchedAd("stitched-ad-3-30235000000", "2026-09-29T16:40:30.253Z", "30.235", "MIDROLL", 1, 2);
    text += stitchedAd("stitched-ad-2-30235000000", "2026-09-29T16:40:00.018Z", "30.235", "MIDROLL", 0, 2);
    check(Hls::parseMedia(text, "https://live/a/media.m3u8", playlist, error), "a mid-roll pod parses");
    check(playlist.cues.size() == 2 && playlist.cues[1].podPosition == 1 && playlist.cues[1].podLength == 2, "two cues, a repeated one kept once");
    check(playlist.segments.size() == 5 && playlist.segments[3].cue == 0 && playlist.segments[4].cue == 1 && playlist.segments[4].discontinuity,
        "each ad in its own cue");
    check(std::isnan(playlist.startOffset) && playlist.liveSequence == -1, "no EXT-X-START, no live sequence");

    // Dates a few milliseconds off the cue's edges, untitled so only the cue makes them ads.
    text = "#EXTM3U\n#EXT-X-TARGETDURATION:5\n" + stitchedAd("stitched-ad-6", "2026-09-29T16:40:00.018Z", "4", "MIDROLL", 0, 1);
    text += segmentLines(start - 0.005, "2.000", "", 1);
    text += segmentLines(start + 1.995, "2.000", "", 2);
    text += segmentLines(start + 3.995, "2.000", "", 3);
    check(Hls::parseMedia(text, "https://live/a/media.m3u8", playlist, error), "a cue with dates off its edges parses");
    check(playlist.segments.size() == 3 && playlist.segments[0].cue == 0 && playlist.segments[1].cue == 0,
        "5 ms before the start is in the cue");
    check(playlist.segments.size() == 3 && playlist.segments[2].cue == -1 && !playlist.segments[2].ad, "5 ms before the end is out");

    // Flagged by its title alone when there's no cue for it, and not at all without dates or titles.
    text = "#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXTINF:2.000,Amazon|1000000000001\nseg-0.ts\n#EXTINF:2.000,live\nseg-1.ts\n#EXTINF:2.000,\nseg-2.ts\n#EXTINF:2.000\nseg-3.ts\n"
           "#EXT-X-START:TIME-OFFSET=-6.5,PRECISE=YES\n";
    check(Hls::parseMedia(text, "https://live/a/media.m3u8", playlist, error), "titles only parse");
    check(playlist.segments.size() == 4 && playlist.segments[0].ad && playlist.segments[0].cue == -1 && playlist.segments[0].programTime == -1,
        "an ad title with no cue or date");
    check(playlist.segments.size() == 4 && !playlist.segments[1].ad && !playlist.segments[2].ad && !playlist.segments[3].ad, "live, empty and no title aren't ads");
    check(playlist.startOffset == -6.5, "a negative EXT-X-START");
}

// Attribute values Twitch sends, or might, that mustn't cost the fields around them.
void safeAttributes()
{
    check(Hls::resolve("https://a.example/x/y.m3u8", "z.ts?src=https://c.example/q") == "https://a.example/x/z.ts?src=https://c.example/q",
        "a URL in a relative reference's query doesn't make it absolute");
    check(Hls::resolve("https://a.example?t=/p/q", "/z.mp4") == "https://a.example/z.mp4", "the origin ends at the query, not at a slash in it");
    {
        Hls::MediaPlaylist titled;
        std::string titledError;
        std::string plain = "#EXTM3U\n#EXT-X-TARGETDURATION:10\n#EXTINF:10, no desc\nfileSequence0.ts\n#EXTINF:10, no desc\nfileSequence1.ts\n#EXT-X-ENDLIST\n";
        check(Hls::parseMedia(plain, "https://a.example/v.m3u8", titled, titledError) && titled.segments.size() == 2, "a playlist with titled segments parses");
        check(titled.segments.size() == 2 && !titled.segments[0].ad && !titled.segments[1].ad, "a title on a plain playlist's segments doesn't make them ads");
    }
    printf("safe attributes\n");
    std::string longText(20000, 'x');
    std::string extra = "X-TV-TWITCH-AD-CLICK-BEACON-ID=\"[redacted]\",X-TV-TWITCH-AD-LOUDNESS=\"-10.980000\","
                        "X-TV-TWITCH-AD-DSA-SS-CONTEXT=\"[\"a\",\"b\"]\",X-QUOTED=\"he said \"hi\", then left\","
                        "X-COMMAS=\"a,b,c,,\",X-LONG=\""
        + longText + "\",X-EMPTY=\"\",X-BARE=12,=\"no name\",,  , X-SPACED=\"x\",junk without equals,X-BRACKET=[redacted],";
    std::string text = "#EXTM3U\n#EXT-X-TARGETDURATION:5\n"
        + stitchedAd("stitched-ad-4", "2026-09-29T16:40:00.000Z", "30.235", "POSTROLL", 2, 3, extra)
        + "#EXT-X-PROGRAM-DATE-TIME:2026-09-29T16:40:00.000Z\n#EXTINF:2.000,Amazon|1000000000001\nseg-0.ts\n";
    Hls::MediaPlaylist playlist;
    std::string error;
    check(Hls::parseMedia(text, "https://live/a/media.m3u8", playlist, error), "parses");
    check(playlist.cues.size() == 1, "the cue comes out");
    if (playlist.cues.size() == 1) {
        auto& cue = playlist.cues[0];
        check(cue.id == "stitched-ad-4" && near(cue.duration, 30.235) && near(cue.start, 1790700000), "id, start and duration intact");
        check(cue.rollType == "POSTROLL" && cue.podPosition == 2 && cue.podLength == 3 && cue.creative == "1000000000001",
            "the fields after the bad values intact");
    }
    check(playlist.segments.size() == 1 && playlist.segments[0].cue == 0, "the segment in it");

    // A value whose closing quote never comes takes the rest of the line with it, and nothing else.
    text = "#EXTM3U\n#EXT-X-TARGETDURATION:5\n"
           "#EXT-X-DATERANGE:ID=\"stitched-ad-5\",CLASS=\"twitch-stitched-ad\",START-DATE=\"2026-09-29T16:40:00.000Z\",DURATION=2,X-TV-TWITCH-AD-ROLL-TYPE=\"MIDROLL\",X-OPEN=\"never closed, X-TV-TWITCH-AD-POD-LENGTH=\"9\"\n"
           "#EXT-X-PROGRAM-DATE-TIME:2026-09-29T16:40:00.000Z\n#EXTINF:2.000,live\nseg-0.ts\n"
           "#EXT-X-PROGRAM-DATE-TIME:2026-09-29T16:40:01.000Z\n#EXTINF:1.000,\nseg-1.ts\n";
    check(Hls::parseMedia(text, "https://live/a/media.m3u8", playlist, error), "an unclosed quote parses");
    check(playlist.cues.size() == 1 && playlist.cues[0].rollType == "MIDROLL" && playlist.cues[0].podLength == 0, "fields before it kept, the swallowed one not");
    check(playlist.segments.size() == 2 && !playlist.segments[0].ad && playlist.segments[0].cue == -1, "a live title inside a cue stays live");
    check(playlist.segments.size() == 2 && playlist.segments[1].ad && playlist.segments[1].cue == 0, "no title inside a cue is an ad");

    // Not a date, so not a cue.
    text = "#EXTM3U\n#EXT-X-TARGETDURATION:5\n#EXT-X-DATERANGE:ID=\"x\",CLASS=\"twitch-stitched-ad\",START-DATE=\"[redacted]\",DURATION=30\n"
           "#EXTINF:2.000,live\nseg-0.ts\n";
    check(Hls::parseMedia(text, "https://live/a/media.m3u8", playlist, error) && playlist.cues.empty() && !playlist.segments[0].ad,
        "a cue with no start date left out");
}

// Each load signs every URL again, init included, and the window moves on by two.
// Two EXT-X-MAPs with the same URI and different byte ranges are two inits, each fetched.
void initRanges()
{
    printf("init ranges\n");
    ScriptedServer server;
    server.master(200, liveMaster("m1"));
    server.media(200, "#EXTM3U\n#EXT-X-VERSION:7\n#EXT-X-TARGETDURATION:2\n#EXT-X-PLAYLIST-TYPE:VOD\n"
                      "#EXT-X-MAP:URI=\"init.mp4\",BYTERANGE=\"5@0\"\n#EXTINF:1.0,\nseg-1.m4s\n#EXT-X-DISCONTINUITY\n"
                      "#EXT-X-MAP:URI=\"init.mp4\",BYTERANGE=\"5@5\"\n#EXTINF:1.0,\nseg-2.m4s\n#EXT-X-ENDLIST\n");
    Collector collector;
    std::string played = playScripted(server, collector, 3, 1);
    size_t inits = 0;
    {
        std::lock_guard<std::mutex> locker(collector.lock);
        for (auto& chunk : collector.got)
            inits += chunk.init;
    }
    check(played == "0D 1D ", "both segments played");
    check(server.count("init.mp4") == 2 && inits == 2, "the second range is fetched and handed on");    printf("  %s\n", played.c_str());
}

void playlistUrls()
{
    printf("URLs that name a playlist\n");
    check(Hls::isHlsUrl("https://example.com/live/master.m3u8"), "a path ending in .m3u8 is HLS");
    check(Hls::isHlsUrl("https://example.com/LIVE.M3U8?token=a.mp4#t=5"), "any case is, whatever the query and fragment say");
    check(!Hls::isHlsUrl("https://example.com/clip.mp4?from=master.m3u8"), ".m3u8 in the query isn't");
    check(!Hls::isHlsUrl("https://example.com/master.m3u8/clip.mp4"), ".m3u8 in the middle of the path isn't");
    check(!Hls::isHlsUrl("m3u8") && !Hls::isHlsUrl(""), "a URL shorter than the extension isn't");
}

void resignedUrls()
{
    printf("re-signed URLs\n");
    ScriptedServer server;
    server.master(200, liveMaster("m1"));
    server.media(200, window(100, 111, "s1", 0, true));
    server.media(200, window(102, 113, "s2", 0, true));
    server.media(200, window(104, 115, "s3", 0, true));
    Collector collector;
    std::string played = playScripted(server, collector, 2.5);
    check(collector.failureText().empty() && !collector.done, "no failure, still going");
    check(played == "109D 110 111 112 113 114 115 ", "each sequence once, in order");
    bool once = true;
    for (int sequence = 109; sequence <= 115; ++sequence)
        once = once && server.count("/seg-" + std::to_string(sequence) + ".ts") == 1;
    check(once, "each segment fetched once, whatever it was signed with");
    check(!server.count("prefetch"), "prefetch URLs never fetched");
    size_t inits = 0;
    {
        std::lock_guard<std::mutex> locker(collector.lock);
        for (auto& chunk : collector.got)
            inits += chunk.init;
    }
    check(inits == 1, "the same init under a new URL handed on once");
    printf("  %s\n", played.c_str());
}

void sequenceJumps()
{
    printf("sequence jumps\n");
    {
        ScriptedServer server;
        server.master(200, liveMaster("m1"));
        server.media(200, window(100, 111, "s1"));
        server.media(200, window(130, 141, "s2"));
        Collector collector;
        std::string played = playScripted(server, collector, 1.5);
        check(collector.failureText().empty(), "no failure");
        check(played == "109D 110 111 139D 140 141 ", "fell out of the window: on from three back from the newest");
        printf("  %s\n", played.c_str());
    }
    {
        ScriptedServer server;
        server.master(200, liveMaster("m1"));
        server.media(200, window(1000, 1011, "s1"));
        server.media(200, window(0, 11, "s2"));
        Collector collector;
        std::string played = playScripted(server, collector, 1.5);
        check(collector.failureText().empty(), "no failure");
        check(played == "1009D 1010 1011 9D 10 11 ", "numbered from 0 again: on from three back from the newest");
        printf("  %s\n", played.c_str());
    }
    {
        ScriptedServer server;
        server.master(200, liveMaster("m1"));
        server.media(200, window(100, 111, "s1"));
        server.media(200, window(98, 109, "s2"));
        server.media(200, window(101, 112, "s3"));
        Collector collector;
        std::string played = playScripted(server, collector, 1.5);
        check(played == "109D 110 111 112 ", "a window a little behind the last one brings nothing again");
    }
}

void datesAndGaps()
{
    printf("dates and gaps\n");
    double utc = Hls::parseDate("2026-09-29T16:23:10.638Z");
    check(near(Hls::parseDate("2026-09-29T18:23:10.638+02:00"), utc) && near(Hls::parseDate("2026-09-29T11:23:10.638-0500"), utc)
            && near(Hls::parseDate("2026-09-29T16:23:10.638+00"), utc),
        "an offset from UTC as +hh:mm, -hhmm or +hh");
    check(Hls::parseDate("2026-09-29T16:23:10+2") < 0 && Hls::parseDate("2026-09-29T16:23:10+25:00") < 0
            && Hls::parseDate("2026-09-29T16:23:10+02:00Z") < 0,
        "an offset that doesn't read isn't a date");

    std::string vod = "#EXTM3U\n#EXT-X-TARGETDURATION:1\n#EXT-X-MEDIA-SEQUENCE:0\n#EXT-X-PLAYLIST-TYPE:VOD\n"
                      "#EXTINF:0.500,\ns0.ts\n#EXT-X-GAP\n#EXTINF:0.500,\ns1.ts\n#EXTINF:0.500,\n#EXT-X-GAP\ns2.ts\n"
                      "#EXTINF:0.500,\ns3.ts\n#EXT-X-ENDLIST\n";
    Hls::MediaPlaylist playlist;
    std::string error;
    check(Hls::parseMedia(vod, "https://live/a/media.m3u8", playlist, error) && playlist.segments.size() == 4, "a playlist with gaps parses");
    check(playlist.segments.size() == 4 && !playlist.segments[0].gap && playlist.segments[1].gap && playlist.segments[2].gap
            && !playlist.segments[3].gap,
        "EXT-X-GAP marks only the segment it comes before, on either side of EXTINF");

    ScriptedServer server;
    server.master(200, liveMaster("m1"));
    server.media(200, vod);
    Collector collector;
    std::string played = playScripted(server, collector, 3);
    check(collector.failureText().empty(), "no failure");
    check(played == "0D 3D ", "gap segments get skipped, and the next one comes after a discontinuity");
    check(server.count("s1.ts") == 0 && server.count("s2.ts") == 0, "gap segments never get fetched");
    check(collector.gaps == "1 2 ", "each skipped gap is told");
    bool startsAfter = false;
    {
        std::lock_guard<std::mutex> locker(collector.lock);
        for (auto& chunk : collector.got)
            startsAfter |= !chunk.init && chunk.sequence == 3 && near(chunk.start, 1.5);
    }
    check(startsAfter, "the segment after the gap starts where the gap ends");
    printf("  %s\n", played.c_str());
}

// Seconds between the first and the last request for URLs holding part, and how many there were
// after the first.
double spread(ScriptedServer& server, const std::string& part, size_t from, size_t& count)
{
    auto log = server.log();
    std::vector<double> times;
    for (auto& request : log) {
        if (request.url.find(part) != std::string::npos)
            times.push_back(request.at);
    }
    count = times.size() > from ? times.size() - from : 0;
    return count ? times.back() - times[from] : 0;
}

void liveEnds()
{
    printf("live endings\n");
    {
        ScriptedServer server;
        server.master(200, liveMaster("m1"));
        server.master(404, "{\"error\":\"transcode_does_not_exist\"}");
        server.media(200, window(100, 111, "s1"));
        server.media(404, "");
        Collector collector;
        playScripted(server, collector, 12);
        size_t dead = 0;
        double over = spread(server, "media.m3u8", 1, dead);
        check(collector.failureText() == "404 HTTP 404" && !collector.done, "404 three times, then the master's 404 reported");
        check(dead == 3 && over > 3.8 && over < 5, "three polls after the last good one, 2 s apart");
        check(server.count("master") == 2, "the master asked once more");
        printf("  %zu dead polls over %.2f s\n", dead, over);
    }
    {
        ScriptedServer server;
        server.master(200, liveMaster("m1"));
        server.master(200, liveMaster("m2"));
        server.media(200, window(100, 111, "s1"));
        server.media(200, "#EXTM3U\n#EXT-X-TARGETDURATION:6\n#EXT-X-MEDIA-SEQUENCE:112\n");
        Collector collector;
        playScripted(server, collector, 20);
        size_t dead = 0;
        spread(server, "media.m3u8", 1, dead);
        check(collector.done && collector.failureText().empty(), "empty three times, the master's new URL empty three more: ended");
        check(dead == 6 && server.count("media.m3u8?sig=m2") == 3 && server.count("master") == 2, "the master asked only once");
    }
    {
        ScriptedServer server;
        server.master(200, liveMaster("m1"));
        server.master(404, "");
        server.media(200, window(100, 111, "s1"));
        server.media(200, window(102, 113, "s2") + "#EXT-X-ENDLIST\n");
        Collector collector;
        std::string played = playScripted(server, collector, 12);
        size_t dead = 0;
        spread(server, "media.m3u8", 1, dead);
        check(played == "109D 110 111 112 113 ", "ENDLIST: the segments in front of it still played");
        check(dead == 3 && collector.failureText() == "404 HTTP 404", "then three polls and the master");
    }
    {
        ScriptedServer server;
        server.master(200, liveMaster("m1"));
        server.master(404, "");
        server.media(200, window(100, 111, "s1"));
        server.media(404, "");
        server.media(404, "");
        server.media(200, window(104, 115, "s2"));
        Collector collector;
        std::string played = playScripted(server, collector, 5.5);
        check(collector.failureText().empty() && !collector.done, "404 twice, then the playlist back: still going");
        check(played == "109D 110 111 112 113 114 115 " && server.count("master") == 1, "on from where it was, no master");
    }
    {
        ScriptedServer server;
        server.master(200, liveMaster("m1"));
        server.master(404, "");
        server.media(200, window(100, 111, "s1"));
        for (uint64_t load = 1; load <= 4; ++load) {
            server.media(0, "");
            server.media(200, window(100 + load, 111 + load, "s" + std::to_string(load)));
        }
        Collector collector;
        std::string played = playScripted(server, collector, 4);
        check(collector.failureText().empty() && !collector.done, "a reset on every reload, each tried again: still going");
        check(played == "109D 110 111 112 113 114 115 " && server.count("master") == 1, "every segment, no master");
    }
}

// A live stream whose playlist and master stop answering keeps trying for as long as setReconnect()
// says, and a 404 still ends it.
// A live master with its audio in a rendition of its own.
std::string liveAudioMaster(const std::string& sig, const std::string& audioSig)
{
    return "#EXTM3U\n#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"aud\",NAME=\"English\",DEFAULT=YES,URI=\"audio/media.m3u8?sig=" + audioSig
        + "\"\n#EXT-X-STREAM-INF:BANDWIDTH=3000000,CODECS=\"avc1.4d401f,mp4a.40.2\",RESOLUTION=1280x720,AUDIO=\"aud\",FRAME-RATE=60.000\n"
          "a/media.m3u8?sig="
        + sig + "\n";
}

// A live pair whose audio playlist stops answering or turns its URL down goes through the same
// master renewal and reconnect time as the variant's own.
void liveAudioRecovers()
{
    printf("live separate audio recovers\n");
    auto separate = [](HlsStream& stream) { stream.setSeparateAudio(true); };
    {
        ScriptedServer server;
        server.master(200, liveAudioMaster("m1", "a1"));
        server.master(200, liveAudioMaster("m2", "a2"));
        server.media(200, window(100, 111, "s1"));
        server.audio(200, window(100, 111, "x1"));
        for (int answer = 0; answer < 3; ++answer)
            server.audio(403, "");
        server.audio(200, window(100, 112, "x2"));
        Collector collector;
        playScripted(server, collector, 4, UINT64_MAX, separate);
        check(collector.failureText().empty(), "the audio URL turned down three times: still going");
        check(server.count("master") == 2 && server.count("audio/media.m3u8?sig=a2") > 0, "on the audio URL the master gave again");
    }
    {
        ScriptedServer server;
        server.master(200, liveAudioMaster("m1", "a1"));
        server.master(0, "");
        server.media(200, window(100, 111, "s1"));
        server.audio(200, window(100, 111, "x1"));
        for (int answer = 0; answer < 8; ++answer)
            server.audio(0, "");
        server.audio(200, window(100, 112, "x2"));
        Collector collector;
        playScripted(server, collector, 8, UINT64_MAX, separate);
        check(collector.failureText().empty(), "the audio playlist with no answer for eight tries: still going");
        check(server.count("audio/media.m3u8") >= 10, "and it gets asked till it answers");
    }
    {
        ScriptedServer server;
        server.master(200, liveAudioMaster("m1", "a1"));
        server.master(ScriptedServer::kCut, "");
        server.media(200, window(100, 111, "s1"));
        server.audio(200, window(100, 111, "x1"));
        for (int answer = 0; answer < 8; ++answer)
            server.audio(ScriptedServer::kCut, "");
        server.audio(200, window(100, 112, "x2"));
        Collector collector;
        playScripted(server, collector, 8, UINT64_MAX, separate);
        check(collector.failureText().empty(), "the audio playlist stalled after its 200 headers eight times: still going");
        check(server.count("audio/media.m3u8") >= 10, "and it gets asked till it answers");
    }
    {
        ScriptedServer server;
        server.master(200, liveAudioMaster("m1", "a1"));
        server.master(0, "");
        server.media(200, window(100, 111, "s1"));
        server.audio(200, window(100, 111, "x1"));
        server.audio(0, "");
        Collector collector;
        playScripted(server, collector, 15, UINT64_MAX, [](HlsStream& stream) {
            stream.setSeparateAudio(true);
            stream.setReconnect(3);
        });
        check(collector.failureText() == "0 Connection reset by peer", "an audio playlist that never answers fails after the time set");
    }
}

void liveReconnects()
{
    printf("live reconnects\n");
    {
        ScriptedServer server;
        server.master(200, liveMaster("m1"));
        server.master(0, "");
        server.media(200, window(100, 111, "s1"));
        for (int answer = 0; answer < 6; ++answer)
            server.media(0, "");
        server.media(200, window(104, 115, "s2"));
        Collector collector;
        std::string played = playScripted(server, collector, 12, 115);
        check(collector.failureText().empty() && !collector.done, "three polls and the master with no answer: still going");
        check(played == "109D 110 111 112 113 114 115 ", "on from where it was once the playlist answers");
        // Two tries at the master, which doesn't answer either.
        check(collector.reconnects == "on off " && server.count("master") == 3, "reconnecting, then not, the master asked once");
        printf("  %s\n", played.c_str());
    }
    {
        ScriptedServer server;
        server.master(200, liveMaster("m1"));
        server.master(0, "");
        server.media(200, window(100, 111, "s1"));
        server.media(0, "");
        Collector collector;
        playScripted(server, collector, 15, UINT64_MAX, [](HlsStream& stream) { stream.setReconnect(3); });
        size_t masters = server.count("master");
        check(collector.failureText() == "0 Connection reset by peer" && collector.reconnects == "on ", "gives up after the time set");
        check(masters >= 3, "asking the master each round");
        printf("  %zu master requests\n", masters);
    }
    {
        ScriptedServer server;
        server.master(200, liveMaster("m1"));
        server.master(0, "");
        server.media(200, window(100, 111, "s1"));
        server.media(0, "");
        Collector collector;
        playScripted(server, collector, 12, UINT64_MAX, [](HlsStream& stream) { stream.setReconnect(0); });
        size_t dead = 0;
        spread(server, "media.m3u8", 1, dead);
        check(collector.failureText() == "0 Connection reset by peer" && collector.reconnects.empty(), "with 0: the master's failure after three polls");
        check(dead == 6 && server.count("master") == 3, "three polls of two tries each, the master once more with two tries");
    }
    {
        ScriptedServer server;
        server.master(200, liveMaster("m1"));
        server.master(404, "");
        server.media(200, window(100, 111, "s1"));
        server.media(0, "");
        Collector collector;
        playScripted(server, collector, 12);
        check(collector.failureText() == "404 HTTP 404" && collector.reconnects.empty(), "no answer and the master's 404: ended, no reconnecting");
    }
    {
        ScriptedServer server;
        server.master(200, liveMaster("m1"));
        server.media(200, window(100, 111, "s1"));
        server.media(200, window(101, 112, "s2"));
        server.failSegments("seg-110", 3);
        Collector collector;
        std::string played = playScripted(server, collector, 6, 112);
        check(played == "109D 110 111 112 ", "a segment with no answer waits for the reload and comes then");
        printf("  %s\n", played.c_str());
    }
    {
        ScriptedServer server;
        server.master(200, liveMaster("m1"));
        server.media(200, window(100, 111, "s1"));
        server.media(200, window(101, 112, "s2"));
        server.failSegments("seg-110", 6);
        Collector collector;
        std::string played = playScripted(server, collector, 8, 112);
        check(played == "109D 111D 112 ", "with no answer after the reload too: skipped");
        printf("  %s\n", played.c_str());
    }
}

// A live playlist, master or segment that stalls after its 200 headers, the way CurlFetcher
// answers one, counts as no answer: the stream holds and reconnects instead of ending or skipping.
void liveCuts()
{
    printf("live cuts\n");
    {
        ScriptedServer server;
        server.master(200, liveMaster("m1"));
        server.master(ScriptedServer::kCut, "");
        server.media(200, window(100, 111, "s1"));
        for (int answer = 0; answer < 6; ++answer)
            server.media(ScriptedServer::kCut, "");
        server.media(200, window(104, 115, "s2"));
        Collector collector;
        std::string played = playScripted(server, collector, 12, 115);
        check(collector.failureText().empty() && !collector.done, "playlist and master stalled after their 200 headers: still going");
        check(played == "109D 110 111 112 113 114 115 " && collector.reconnects == "on off ", "reconnecting, then on from where it was");
    }
    {
        ScriptedServer server;
        server.master(200, liveMaster("m1"));
        server.media(200, window(100, 111, "s1"));
        server.media(200, window(101, 112, "s2"));
        server.failSegments("seg-110", 3, true);
        Collector collector;
        std::string played = playScripted(server, collector, 6, 112);
        check(played == "109D 110 111 112 ", "a segment stalled after its 200 headers waits for the reload too");
    }
}

// FfmpegBackend's PrimedFetcher: a primed answer says where it came from, a kept master answers
// the first request after a start only, and limits reach the real fetcher.
void primedAnswers()
{
    printf("primed answers\n");
    LimitedServer limited;
    PrimedFetcher primed(limited);
    std::atomic<bool> stop { false };
    primed.prime("https://fake/master.m3u8", liveMaster("m1"), true, "https://cdn/x/master.m3u8");
    Response first = primed.get("https://fake/master.m3u8", stop);
    check(first.ok() && first.url == "https://cdn/x/master.m3u8", "a primed master answers with the URL it came from");
    Response again = primed.get("https://fake/master.m3u8", stop);
    auto masters = [&] {
        auto log = limited.server.log();
        return std::count(log.begin(), log.end(), "https://fake/master.m3u8");
    };
    check(again.ok() && masters() == 1, "the next request for it goes to the server");
    primed.startOver();
    Response seek = primed.get("https://fake/master.m3u8", stop);
    check(seek.ok() && masters() == 1, "after a start over the kept master answers once more");
    Limits limits;
    limits.maxBody = 1234;
    limits.totalSeconds = 56;
    primed.getLimited("https://fake/other.m3u8", limits, stop);
    Limits passed = limited.limits("playlist");
    check(passed.maxBody == 1234 && passed.totalSeconds == 56, "limits reach the real fetcher");
}

// A probe's master and media playlist that redirected, primed the way FfmpegBackend primes them:
// the variant and segment URLs resolve against where each answered from.
void primedRedirect()
{
    printf("primed redirect\n");
    ScriptedServer server;
    server.master(404, "");
    server.media(404, "");
    PrimedFetcher primed(server);
    primed.prime("https://live/master.m3u8", liveMaster("m1"), true, "https://cdn/x/master.m3u8");
    primed.prime("https://cdn/x/a/media.m3u8?sig=m1", window(100, 103, "v") + "#EXT-X-ENDLIST\n", true,
        "https://edge/y/media.m3u8");
    Collector collector;
    collector.fixedAhead = 10;
    HlsStream stream(primed, collector, 100, 720);
    stream.start("https://live/master.m3u8", 0, -1);
    for (int wait = 0; wait < 60 && collector.segments() < 2 && collector.failureText().empty(); ++wait)
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    stream.stop();
    check(collector.failureText().empty() && collector.segments() >= 2, "the redirected playlists play");
    check(server.count("https://edge/y/seg-") >= 2 && server.count("m3u8") == 0, "segments come from where the media playlist answered");
}

// A live master primed from the probe: once the media playlist's URL is turned down, the master
// asked again comes from the server with the new URL, not from what was primed.
void primedRenewal()
{
    printf("primed renewal\n");
    ScriptedServer server;
    server.master(200, liveMaster("m2"));
    for (int answer = 0; answer < 3; ++answer)
        server.media(403, "");
    server.media(200, window(104, 115, "s2"));
    PrimedFetcher primed(server);
    primed.prime("https://live/master.m3u8", liveMaster("m1"), true);
    primed.prime("https://live/a/media.m3u8?sig=m1", window(100, 111, "s1"), false);
    Collector collector;
    HlsStream stream(primed, collector, 100, 720);
    stream.start("https://live/master.m3u8", 0, -1);
    for (int wait = 0; wait < 240 && server.count("media.m3u8?sig=m2") == 0 && collector.failureText().empty(); ++wait)
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    stream.stop();
    check(collector.failureText().empty() && server.count("master") == 1, "the master is asked of the server");
    check(server.count("media.m3u8?sig=m2") > 0, "and the stream goes on at its new URL");
}

// How far back a live stream starts: two with a rate that carries the variant twice over.
void liveStartDepth()
{
    printf("live start depth\n");
    struct Case {
        const char* what;
        int segments;
        double rate;
        const char* expected;
        int back;
        const char* why;
    };
    const Case cases[] = {
        { "10 Mbit/s for 3: two back", 0, 10e6, "110D 111 ", 2, "segments came at 10.0 Mbit/s for 3.0 Mbit/s" },
        { "4 Mbit/s for 3: three back", 0, 4e6, "109D 110 111 ", 3, "segments came at 4.0 Mbit/s for 3.0 Mbit/s, under twice over" },
        { "no rate: three back", 0, 0, "109D 110 111 ", 3, "no rate known yet" },
        { "set to 2 with no rate: two back", 2, 0, "110D 111 ", 2, "as set" },
    };
    for (auto& test : cases) {
        ScriptedServer server;
        server.master(200, liveMaster("m1"));
        server.media(200, window(100, 111, "s1"));
        Collector collector;
        std::string played = playScripted(server, collector, 3, 111, [&](HlsStream& stream) { stream.setLiveStart(test.segments, test.rate); });
        check(played == test.expected && collector.startedBack == test.back && collector.startedWhy == test.why, test.what);
        printf("  %s(%s)\n", played.c_str(), collector.startedWhy.c_str());
    }
}

// The way StreamPlayer tells HlsStream what the decoder keeps up with: 70 million pixels a second.
// A live window of segments numbered from first, one per duration, with ENDLIST when ended.
std::string timedWindow(uint64_t first, const std::vector<std::string>& durations, bool ended)
{
    std::string text = "#EXTM3U\n#EXT-X-VERSION:6\n#EXT-X-TARGETDURATION:6\n#EXT-X-MEDIA-SEQUENCE:" + std::to_string(first) + "\n";
    for (size_t index = 0; index < durations.size(); ++index)
        text += "#EXTINF:" + durations[index] + ",live\nseg-" + std::to_string(first + index) + ".ts?sig=e\n";
    if (ended)
        text += "#EXT-X-ENDLIST\n";
    return text;
}

// The edge's cushion as each segment comes, and the wait a stall takes from it.
void edgeCushions()
{
    printf("edge cushions\n");
    auto cushions = [](const Collector& collector) {
        std::string text;
        char value[16];
        for (double cushion : collector.cushions) {
            snprintf(value, sizeof value, "%.2f ", cushion);
            text += value;
        }
        return text;
    };
    {
        ScriptedServer server;
        server.master(200, liveMaster("e1"));
        server.media(200, window(100, 111, "e1"));
        Collector collector;
        std::string played = playScripted(server, collector, 3, 111);
        std::string got = cushions(collector);
        check(played == "109D 110 111 " && got == "0.00 0.00 1.50 ", "three 0.5 s segments at the edge: only the newest carries 1.5 s");
        printf("  %s: %s\n", played.c_str(), got.c_str());
    }
    {
        // An ad's short closing segment last.
        std::vector<std::string> durations(11, "2.000");
        durations.push_back("0.235");
        ScriptedServer server;
        server.master(200, liveMaster("e2"));
        server.media(200, timedWindow(100, durations, false));
        Collector collector;
        std::string played = playScripted(server, collector, 3, 111);
        std::string got = cushions(collector);
        check(played == "109D 110 111 " && got == "0.00 0.00 6.00 ", "a 0.235 s closing segment doesn't shrink the cushion");
        printf("  %s: %s\n", played.c_str(), got.c_str());
    }
    {
        ScriptedServer server;
        server.master(200, liveMaster("e3"));
        server.media(200, timedWindow(100, { "2.000", "2.000", "2.000" }, true));
        Collector collector;
        std::string played = playScripted(server, collector, 3, 102);
        std::string got = cushions(collector);
        check(played == "100D 101 102 " && got == "0.00 0.00 0.00 ", "an ended playlist has no edge");
        printf("  %s: %s\n", played.c_str(), got.c_str());
    }
    // StreamPlayer's numbers: 1 s to start, 0.1 s of slack.
    check(edgeWait(0, 0, 1, 0.1) == 1, "a stall away from the edge waits for 1 s");
    check(near(edgeWait(6, 0.5, 1, 0.1), 5.9), "a stall at the edge waits for the cushion less the slack");
    check(near(edgeWait(6, 5.9, 1, 0.1), 5.9), "and keeps waiting for it while the cushion's time hasn't passed");
    check(edgeWait(6, 6, 1, 0.1) == 1, "past the cushion's time it takes 1 s, like a fresh start");
    check(edgeWait(0.5, 0, 1, 0.1) == 1, "a cushion under 1 s never waits for less than a start");
}

void playable()
{
    printf("playable variants\n");
    const std::string source = "#EXT-X-MEDIA:TYPE=VIDEO,GROUP-ID=\"chunked\",NAME=\"1080p60 (source)\"\n"
                               "#EXT-X-STREAM-INF:BANDWIDTH=8000000,RESOLUTION=1920x1080,VIDEO=\"chunked\",FRAME-RATE=60.000\n"
                               "c/media.m3u8\n";
    const std::string rest = "#EXT-X-MEDIA:TYPE=VIDEO,GROUP-ID=\"720p60\",NAME=\"720p60\"\n"
                             "#EXT-X-STREAM-INF:BANDWIDTH=3000000,RESOLUTION=1280x720,VIDEO=\"720p60\",FRAME-RATE=60.000\n"
                             "a/media.m3u8\n"
                             "#EXT-X-MEDIA:TYPE=VIDEO,GROUP-ID=\"1080p30\",NAME=\"1080p30\"\n"
                             "#EXT-X-STREAM-INF:BANDWIDTH=4500000,RESOLUTION=1920x1080,VIDEO=\"1080p30\",FRAME-RATE=30.000\n"
                             "b/media.m3u8\n";
    const std::string audio = "#EXT-X-STREAM-INF:BANDWIDTH=160000,CODECS=\"mp4a.40.2\",VIDEO=\"audio_only\"\n"
                              "d/media.m3u8\n";
    auto keeps = [](const Hls::Variant& variant) { return withinPixelRate(variant, 70e6); };
    for (int round = 0; round < 2; ++round) {
        FakeServer server;
        server.setMaster(round ? source + audio : source + rest + audio);
        Collector collector;
        HlsStream stream(server, collector, 100, 720);
        stream.setPlayable(keeps);
        stream.start("https://fake/master.m3u8", 0, -1);
        for (int wait = 0; wait < 50 && !collector.segments(); ++wait)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        stream.stop();
        check(collector.segments() && collector.failureText().empty(), "plays");
        std::lock_guard<std::mutex> locker(collector.lock);
        if (!round) {
            check(collector.detail.find("left out 1080p60 (source) 1920x1080 60 fps 8.00 Mbit/s (too fast)") != std::string::npos
                    && collector.detail.find("listed 1080p30 1920x1080 30 fps 4.50 Mbit/s, 720p60 1280x720 60 fps 3.00 Mbit/s") != std::string::npos,
                ("the master line lists what stays and what is left out with the reason: " + collector.detail).c_str());
            check(collector.choseName == "720p60" && collector.choseWhy.find("the stream's pick, the highest up to 720 lines") == 0,
                ("the start says its variant and why: " + collector.choseName + ", " + collector.choseWhy).c_str());
            check(collector.names == "1080p30 720p60 audio_only ", "1080p60 left out, 1080p30 kept");
            check(!collector.got.empty() && collector.got[0].body == "a/init-a.mp4", "its own pick still 720p60");
        } else {
            check(collector.detail.find("; left out none; nothing else with video, kept 1080p60 (source) anyway") != std::string::npos,
                ("the master line says the source stays anyway: " + collector.detail).c_str());
            check(collector.names == "1080p60 (source) audio_only ", "nothing else with video: the source stays");
            check(!collector.got.empty() && collector.got[0].body == "c/init-c.mp4", "and plays");
        }
    }
    {
        // TwitchU lifts the limit to 130 million: the source is listed.
        Hls::Variant source1080;
        source1080.width = 1920;
        source1080.height = 1080;
        source1080.frameRate = 60;
        Hls::Variant tall1440 = source1080;
        tall1440.width = 2560;
        tall1440.height = 1440;
        Hls::Variant unknown1080 = source1080;
        unknown1080.frameRate = 0;
        check(!withinPixelRate(source1080, 70e6) && withinPixelRate(source1080, 130e6), "1080p60 is out at 70 million and in at 130");
        check(!withinPixelRate(tall1440, 130e6) && withinPixelRate(tall1440, 0), "1440p60 is out at 130 million, in with no limit");
        check(!withinPixelRate(unknown1080, 70e6) && withinPixelRate(unknown1080, 130e6), "an unknown frame rate counts as 60");
        FakeServer server;
        server.setMaster(source + rest + audio);
        Collector collector;
        HlsStream stream(server, collector, 100, 720);
        stream.setPlayable([](const Hls::Variant& variant) { return withinPixelRate(variant, 130e6); });
        stream.start("https://fake/master.m3u8", 0, -1);
        for (int wait = 0; wait < 50 && !collector.segments(); ++wait)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        stream.stop();
        std::lock_guard<std::mutex> locker(collector.lock);
        check(collector.names == "1080p60 (source) 1080p30 720p60 audio_only ", ("with 130 million the source is listed: " + collector.names).c_str());
        check(collector.detail.find("left out none") != std::string::npos, ("and nothing is left out: " + collector.detail).c_str());
        check(collector.choseName == "720p60", ("automatic still starts at 720 lines: " + collector.choseName).c_str());
        {
            // Automatic never climbs to the source, however fast the connection is; a menu pick of it holds.
            FakeServer fast;
            fast.setMaster(source + rest + audio);
            for (int number = 90; number < 130; ++number)
                fast.setRate(number, 60e6);
            Collector autoCollector;
            HlsStream autoStream(fast, autoCollector, 100, 720);
            autoStream.setPlayable([](const Hls::Variant& variant) { return withinPixelRate(variant, 130e6); });
            autoStream.start("https://fake/master.m3u8", 0, -1);
            for (int wait = 0; wait < 50 && !autoCollector.segments(); ++wait)
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            autoStream.stop();
            std::lock_guard<std::mutex> autoLocker(autoCollector.lock);
            check(autoCollector.choseName == "720p60" && autoCollector.picks.find("1080p") == std::string::npos,
                ("automatic on a fast connection stays under 1080: " + autoCollector.choseName + ", " + autoCollector.picks).c_str());
            FakeServer manual;
            manual.setMaster(source + rest + audio);
            Collector manualCollector;
            HlsStream manualStream(manual, manualCollector, 100, 720);
            manualStream.setPlayable([](const Hls::Variant& variant) { return withinPixelRate(variant, 130e6); });
            manualStream.start("https://fake/master.m3u8", 0, 0);
            for (int wait = 0; wait < 50 && !manualCollector.segments(); ++wait)
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            manualStream.stop();
            std::lock_guard<std::mutex> manualLocker(manualCollector.lock);
            check(manualCollector.choseName == "1080p60 (source)" && manualCollector.choseWhy == "asked for" && manualCollector.picks.empty(),
                ("a menu pick of the source plays it and no automatic switch moves off it: " + manualCollector.choseName + ", " + manualCollector.choseWhy).c_str());
        }
        {
            // Nothing at or under 720 lines: automatic takes the lowest rate, and says so; a pick holds.
            const std::string tall = source
                + "#EXT-X-MEDIA:TYPE=VIDEO,GROUP-ID=\"1080p30\",NAME=\"1080p30\"\n"
                  "#EXT-X-STREAM-INF:BANDWIDTH=4500000,RESOLUTION=1920x1080,VIDEO=\"1080p30\",FRAME-RATE=30.000\n"
                  "b/media.m3u8\n"
                + audio;
            FakeServer tallServer;
            tallServer.setMaster(tall);
            Collector tallCollector;
            HlsStream tallStream(tallServer, tallCollector, 100, 720);
            tallStream.setPlayable([](const Hls::Variant& variant) { return withinPixelRate(variant, 130e6); });
            tallStream.start("https://fake/master.m3u8", 0, -1);
            for (int wait = 0; wait < 50 && !tallCollector.segments(); ++wait)
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            tallStream.stop();
            std::lock_guard<std::mutex> tallLocker(tallCollector.lock);
            check(tallCollector.choseName == "1080p30" && tallCollector.choseWhy.find("nothing up to 720 lines, the lowest rate") != std::string::npos,
                ("with nothing at or under 720 lines automatic takes the lowest rate, not the highest 1080: " + tallCollector.choseName + ", " + tallCollector.choseWhy).c_str());
            FakeServer only;
            only.setMaster(source + audio);
            Collector onlyCollector;
            HlsStream onlyStream(only, onlyCollector, 100, 720);
            onlyStream.setPlayable([](const Hls::Variant& variant) { return withinPixelRate(variant, 130e6); });
            onlyStream.start("https://fake/master.m3u8", 0, -1);
            for (int wait = 0; wait < 50 && !onlyCollector.segments(); ++wait)
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            onlyStream.stop();
            std::lock_guard<std::mutex> onlyLocker(onlyCollector.lock);
            check(onlyCollector.choseName == "1080p60 (source)" && onlyCollector.choseWhy.find("nothing up to 720 lines") != std::string::npos,
                ("a source-only master plays the source and the start line says why: " + onlyCollector.choseName + ", " + onlyCollector.choseWhy).c_str());
        }
    }
}

// The parts of a master's line the filters read: the first video codec, and whether there's any.
void codecs()
{
    printf("codecs\n");
    const std::string master = "#EXTM3U\n"
                               "#EXT-X-STREAM-INF:BANDWIDTH=3400000,CODECS=\"avc1.64001F,mp4a.40.2\",RESOLUTION=1280x720,VIDEO=\"720p60\"\n"
                               "a/media.m3u8\n"
                               "#EXT-X-STREAM-INF:BANDWIDTH=8000000,CODECS=\"mp4a.40.2, hvc1.1.6.L120.90\",RESOLUTION=1920x1080,VIDEO=\"chunked\"\n"
                               "b/media.m3u8\n"
                               "#EXT-X-STREAM-INF:BANDWIDTH=7000000,CODECS=\"av01.0.08M.08,mp4a.40.2\",RESOLUTION=1920x1080,VIDEO=\"av1\"\n"
                               "c/media.m3u8\n"
                               "#EXT-X-STREAM-INF:BANDWIDTH=1400000,RESOLUTION=852x480,VIDEO=\"480p30\"\n"
                               "d/media.m3u8\n"
                               "#EXT-X-STREAM-INF:BANDWIDTH=160000,CODECS=\"mp4a.40.2\",VIDEO=\"audio_only\"\n"
                               "e/media.m3u8\n"
                               "#EXT-X-STREAM-INF:BANDWIDTH=9000000,CODECS=\"hev1.1.6.L153.B0\",VIDEO=\"nores\"\n"
                               "f/media.m3u8\n";
    std::vector<Hls::Variant> variants;
    std::string error;
    check(Hls::parseMaster(master, "https://fake/master.m3u8", variants, error) && variants.size() == 6, "parses six");
    if (variants.size() != 6)
        return;
    check(variants[0].videoCodec == "avc1" && !variants[0].audioOnly, "avc1 first in the list");
    check(variants[1].videoCodec == "hvc1", "hvc1 found after the audio codec");
    check(variants[2].videoCodec == "av01", "av01 found");
    check(variants[3].videoCodec.empty() && !variants[3].audioOnly, "no CODECS: no codec, and it has video");
    check(variants[4].videoCodec.empty() && variants[4].audioOnly, "audio codec only: audio only");
    check(variants[5].videoCodec == "hev1" && !variants[5].audioOnly, "hev1 with no resolution isn't audio only");
}

struct Chosen {
    std::string names;
    std::string summary;
    std::string first;
    std::string failure;
};

Chosen choose(const std::string& master, std::function<bool(const Hls::Variant&)> playable = nullptr, uint32_t maxHeight = 2000,
    std::function<std::string(const Hls::Variant&)> decodable = nullptr)
{
    FakeServer server;
    server.setMaster(master);
    Collector collector;
    HlsStream stream(server, collector, 100, maxHeight);
    if (playable)
        stream.setPlayable(playable);
    if (decodable)
        stream.setDecodable(decodable);
    stream.start("https://fake/master.m3u8", 0, -1);
    for (int wait = 0; wait < 50 && !collector.segments() && collector.failureText().empty(); ++wait)
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    stream.stop();
    std::lock_guard<std::mutex> locker(collector.lock);
    Chosen chosen;
    chosen.names = collector.names;
    chosen.summary = collector.summary;
    chosen.failure = collector.failure;
    if (!collector.got.empty())
        chosen.first = collector.got[0].body;
    return chosen;
}

// A rung as the older master writes it: an EXT-X-MEDIA line, and avc1 on every rung.
std::string oldRung(const char* group, const char* name, unsigned bandwidth, const char* size, const char* folder)
{
    return std::string("#EXT-X-MEDIA:TYPE=VIDEO,GROUP-ID=\"") + group + "\",NAME=\"" + name + "\"\n"
        + "#EXT-X-STREAM-INF:BANDWIDTH=" + std::to_string(bandwidth) + ",CODECS=\"avc1.4D401F,mp4a.40.2\",RESOLUTION=" + size
        + ",VIDEO=\"" + group + "\",FRAME-RATE=30.000\n" + folder + "/media.m3u8\n";
}

// A rung as the newer master writes it: no EXT-X-MEDIA, and the rung's own codec.
std::string newRung(const char* name, unsigned bandwidth, const char* codec, const char* size, const char* folder)
{
    return std::string("#EXT-X-STREAM-INF:BANDWIDTH=") + std::to_string(bandwidth) + ",CODECS=\"" + codec + ",mp4a.40.2\",RESOLUTION=" + size
        + ",VIDEO=\"" + name + "\",FRAME-RATE=60.000,STABLE-VARIANT-ID=\"" + name + "\"\n" + folder + "/media.m3u8\n";
}

const char* const kAudioOnly = "#EXT-X-STREAM-INF:BANDWIDTH=160000,CODECS=\"mp4a.40.2\",VIDEO=\"audio_only\"\n"
                               "h/media.m3u8\n";

void variantFilters()
{
    printf("variant filters\n");
    // Older style: nothing to leave out.
    auto chosen = choose(kAudioOnly + oldRung("480p30", "480p", 1300000, "852x480", "b") + oldRung("720p30", "720p", 2400000, "1280x720", "a"));
    check(chosen.names == "720p 480p audio_only ", "older master: every rung, audio last");
    check(chosen.summary == "3 variants, none left out", "older master: says none left out");
    check(chosen.first == "a/init-a.mp4", "older master: plays the 720p");

    // Newer style, in an order of its own: portrait, HEVC and AV1 rungs the console can't use.
    auto keepsSlow = [](const Hls::Variant& variant) {
        return static_cast<double>(variant.width) * variant.height * 60 <= 70e6;
    };
    std::string newer = newRung("720p60-portrait", 4000000, "avc1.64001F", "720x1280", "d") + newRung("480p", 1400000, "avc1.4D401F", "852x480", "b")
        + newRung("chunked", 8000000, "hvc1.1.6.L120.90", "1920x1080", "e") + kAudioOnly + newRung("720p60", 3400000, "avc1.4D401F", "1280x720", "a")
        + newRung("1080p30", 6000000, "hev1.1.6.L120.90", "1920x1080", "f") + newRung("360p", 700000, "avc1.4D401E", "640x360", "c")
        + newRung("1080p60", 5500000, "avc1.640028", "1920x1080", "g") + newRung("av1", 7000000, "av01.0.08M.08", "1920x1080", "i");
    chosen = choose(newer, keepsSlow);
    check(chosen.names == "720p60 480p 360p audio_only ", "newer master: H.264, landscape and playable rungs, audio last");
    check(chosen.summary == "5 of 9 left out: 2 hevc, 1 av1, 1 portrait, 1 too fast", "newer master: says what it left out");
    check(chosen.first == "a/init-a.mp4", "newer master: plays the 720p60, not the portrait rung or the source");
    chosen = choose(newer);
    check(chosen.names == "1080p60 720p60 480p 360p audio_only ", "without a pixel rate the 1080p60 stays");
    check(chosen.summary == "4 of 9 left out: 2 hevc, 1 av1, 1 portrait", "and only the other four are left out");

    // Every rung with video filtered: the cheapest avc1 stays, the audio only one too.
    std::string none = newRung("chunked", 8000000, "hvc1.1.6.L120.90", "1920x1080", "e") + newRung("av1", 7000000, "av01.0.08M.08", "1920x1080", "i")
        + newRung("720p-portrait", 2000000, "avc1.4D401F", "720x1280", "d") + newRung("1080p-portrait", 4000000, "avc1.640028", "1080x1920", "g") + kAudioOnly;
    chosen = choose(none);
    check(chosen.names == "720p-portrait audio_only ", "all filtered: the cheapest avc1 and the audio only one");
    check(chosen.summary == "3 of 5 left out: 1 hevc, 1 av1, 1 portrait; nothing left with video, kept 720p-portrait", "all filtered: says what it kept");
    check(chosen.first == "d/init-d.mp4" && chosen.failure.empty(), "all filtered: plays the one it kept");

    // Only AV1 and HEVC: nothing is left to play but the audio.
    chosen = choose(newRung("chunked", 8000000, "hvc1.1.6.L120.90", "1920x1080", "e") + newRung("av1", 7000000, "av01.0.08M.08", "1920x1080", "i") + kAudioOnly);
    check(chosen.names == "audio_only " && chosen.summary == "2 of 3 left out: 1 hevc, 1 av1", "no avc1 at all: the audio only one stays");
    chosen = choose(newRung("chunked", 8000000, "hvc1.1.6.L120.90", "1920x1080", "e"));
    check(chosen.failure.find("no variant") != std::string::npos, "no avc1 and no audio: the master lists no variant");
}

// A rung as Reddit writes it: portrait, two audio groups, 30 fps.
std::string redditRung(const char* name, unsigned bandwidth, const char* size, const char* folder, const char* audio)
{
    return std::string("#EXT-X-STREAM-INF:BANDWIDTH=") + std::to_string(bandwidth) + ",CODECS=\"avc1.4d401f,mp4a.40.2\",RESOLUTION=" + size
        + ",FRAME-RATE=30.000,AUDIO=\"" + audio + "\",VIDEO=\"" + name + "\"\n" + folder + "/media.m3u8\n";
}

void portraitRenditions()
{
    printf("portrait renditions\n");
    // Every rendition portrait: all stay, and the start is the 640p (long side under 720).
    std::string reddit = "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"audio-64\",NAME=\"Audio\",DEFAULT=YES,URI=\"HLS_AUDIO_64.m3u8\"\n"
                         "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"audio-128\",NAME=\"Audio\",DEFAULT=YES,URI=\"HLS_AUDIO_128.m3u8\"\n"
        + redditRung("1280p", 2800000, "720x1280", "e", "audio-128") + redditRung("854p", 1500000, "480x854", "d", "audio-128")
        + redditRung("640p", 800000, "360x640", "c", "audio-64") + redditRung("480p", 500000, "270x480", "b", "audio-64")
        + redditRung("392p", 250000, "220x392", "a", "audio-64");
    auto playable = [](const Hls::Variant& variant) { return static_cast<double>(variant.width) * variant.height * variant.frameRate <= 70e6; };
    auto chosen = choose(reddit, playable, 720);
    check(chosen.summary == "5 variants, none left out", "reddit master: no portrait rung is left out");
    check(chosen.first == "c/init-c.mp4", "reddit master: starts on the 640p, not the 392p");
    chosen = choose(reddit, nullptr, 720);
    check(chosen.first == "c/init-c.mp4", "reddit master: same start without a pixel rate");
    // A cap under the long side of every rung still has the shortest to play.
    chosen = choose(reddit, playable, 300);
    check(chosen.first == "a/init-a.mp4", "reddit master: a small cap plays the 392p");

    // A landscape rung beside portrait ones: the portrait ones go, as before.
    chosen = choose(reddit + newRung("720p", 3000000, "avc1.4D401F", "1280x720", "f"), playable, 720);
    check(chosen.summary == "5 of 6 left out: 5 portrait", "mixed master: portrait rungs left out");
    check(chosen.first == "f/init-f.mp4", "mixed master: plays the landscape rung");

    // A Twitch-like master: landscape only, nothing about portrait changes.
    std::string twitch = newRung("720p60", 3400000, "avc1.4D401F", "1280x720", "a") + newRung("480p", 1400000, "avc1.4D401F", "852x480", "b")
        + newRung("360p", 700000, "avc1.4D401E", "640x360", "c") + kAudioOnly;
    chosen = choose(twitch, playable, 720);
    check(chosen.summary == "4 variants, none left out" && chosen.first == "a/init-a.mp4", "twitch master: unchanged, plays the 720p60");
    chosen = choose(twitch, playable, 400);
    check(chosen.first == "c/init-c.mp4", "twitch master: a cap of 400 plays the 360p");
}

// A Reddit ladder with a 1080x1920 rung on top, played at 30 Mbit/s with the cap at 1080 lines so
// nothing but the decoder's block holds the climb back.
void decoderLadder()
{
    printf("ladder within the decoder's block\n");
    const DecoderBlock block { 1920, 1088, 10, 2 * 1024 * 1024 };
    auto decodable = [&block](const Hls::Variant& variant) {
        return variant.width && variant.height ? decoderFitOver(variant.width, variant.height, 10, 2 * 1024 * 1024, block) : std::string();
    };
    std::string reddit = "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"audio-64\",NAME=\"Audio\",DEFAULT=YES,URI=\"HLS_AUDIO_64.m3u8\"\n"
                         "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"audio-128\",NAME=\"Audio\",DEFAULT=YES,URI=\"HLS_AUDIO_128.m3u8\"\n"
        + redditRung("1920p", 6000000, "1080x1920", "f", "audio-128") + redditRung("1280p", 2800000, "720x1280", "e", "audio-128")
        + redditRung("854p", 1500000, "480x854", "d", "audio-128") + redditRung("640p", 800000, "360x640", "c", "audio-64")
        + redditRung("480p", 500000, "270x480", "b", "audio-64") + redditRung("392p", 250000, "220x392", "a", "audio-64");
    auto play = [&](HlsStream& stream, Collector& collector) {
        {
            std::lock_guard<std::mutex> locker(collector.lock);
            collector.got.clear();
            collector.counted = 0;
        }
        collector.picks.clear();
        collector.done = false;
        stream.start("https://fake/master.m3u8", 0, -1);
        for (int wait = 0; wait < 80 && !collector.done; ++wait)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        stream.stop();
        std::string played;
        std::lock_guard<std::mutex> locker(collector.lock);
        for (auto& chunk : collector.got) {
            if (!chunk.init)
                played += chunk.body[0];
        }
        return played;
    };

    // Without the block's say, the climb goes to the 1080x1920 rung.
    {
        FakeServer server;
        server.setMaster(reddit);
        server.setRate(0, 30e6);
        Collector collector;
        collector.limit = 10;
        HlsStream stream(server, collector, 100, 1080);
        std::string played = play(stream, collector);
        check(played.find('f') != std::string::npos, "no block: the 30 Mbit/s climb reaches the 1080x1920 rung");
        printf("  %s\n", played.c_str());
    }

    FakeServer server;
    server.setMaster(reddit);
    server.setRate(0, 30e6);
    Collector collector;
    collector.limit = 10;
    HlsStream stream(server, collector, 100, 1080);
    stream.setDecodable(decodable);
    std::string played = play(stream, collector);
    check(collector.done && collector.failureText().empty(), "10 segments, no failure");
    check(collector.summary == "1 of 6 left out: 1 too big", "the 1080x1920 rung is left out as too big");
    check(collector.detail.find("1080x1920") != std::string::npos
            && collector.detail.find("(too big, needs 3600 KiB a picture, 3264 KiB set aside)") != std::string::npos,
        "with the bytes it needs and what's set aside");
    check(played.find('f') == std::string::npos && !played.empty() && played.back() == 'e',
        "the climb tops out at the 720x1280 rung, which fits");
    printf("  %s; %s\n", played.c_str(), collector.summary.c_str());

    // The 720x1280 picture turned down after all: the picks stay under it for this URL.
    stream.refusePictures(720, 1280);
    played = play(stream, collector);
    check(played.find('e') == std::string::npos && played.find('f') == std::string::npos && !played.empty() && played.back() == 'd',
        "stepped down: tops out at the 480x854 rung");
    printf("  %s\n", played.c_str());
    // A bigger refusal after doesn't undo the smaller one.
    stream.refusePictures(1080, 1920);
    played = play(stream, collector);
    check(!played.empty() && played.back() == 'd', "a later, bigger refusal keeps the smaller limit");

    // Landscape rungs pick exactly as before with the block's say.
    std::string twitch = newRung("1080p60", 6000000, "avc1.64002A", "1920x1080", "a") + newRung("720p60", 3400000, "avc1.4D401F", "1280x720", "b")
        + newRung("480p", 1400000, "avc1.4D401F", "852x480", "c") + kAudioOnly;
    auto withBlock = [&](uint32_t maxHeight) {
        FakeServer landscape;
        landscape.setMaster(twitch);
        Collector seen;
        HlsStream picked(landscape, seen, 100, maxHeight);
        picked.setDecodable(decodable);
        picked.start("https://fake/master.m3u8", 0, -1);
        for (int wait = 0; wait < 50 && !seen.segments() && seen.failureText().empty(); ++wait)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        picked.stop();
        std::lock_guard<std::mutex> locker(seen.lock);
        return std::make_pair(seen.summary, seen.got.empty() ? std::string() : seen.got[0].body);
    };
    auto choice = withBlock(1080);
    check(choice.first == "4 variants, none left out" && choice.second == "a/init-a.mp4", "landscape at 1080: 1080p60 kept and picked");
    choice = withBlock(720);
    check(choice.first == "4 variants, none left out" && choice.second == "b/init-b.mp4", "landscape at 720: 720p60 picked");

    // Every rung with video too big: none is kept to fail at setup, the audio only one plays.
    auto oversized = choose(newRung("1080p-portrait", 4000000, "avc1.640028", "1080x1920", "g")
            + newRung("2160p-portrait", 9000000, "avc1.640033", "2160x3840", "j") + kAudioOnly,
        nullptr, 4000, decodable);
    check(oversized.names == "audio_only " && oversized.summary == "2 of 3 left out: 2 too big",
        "all too big: no rung kept anyway, the audio only one stays");
}

// The newer master on a live stream, each variant signed with sig, in the order given.
std::string signedMaster(const std::vector<std::string>& rungs, const std::string& sig)
{
    std::string master = "#EXTM3U\n";
    for (auto& rung : rungs)
        master += rung;
    for (size_t at = master.find("/media.m3u8"); at != std::string::npos; at = master.find("/media.m3u8", at + 1))
        master.insert(at + 11, "?sig=" + sig);
    return master;
}

// A newer master asked again after the live playlist goes quiet gets the same filter, in its own
// order, and the line about it comes once.
void filteredReask()
{
    printf("filtered master asked again\n");
    std::vector<std::string> rungs = { newRung("720p60-portrait", 4000000, "avc1.64001F", "720x1280", "d"),
        newRung("chunked", 8000000, "hvc1.1.6.L120.90", "1920x1080", "e"), newRung("720p60", 3400000, "avc1.4D401F", "1280x720", "a"),
        newRung("480p", 1400000, "avc1.4D401F", "852x480", "b"), newRung("av1", 7000000, "av01.0.08M.08", "1920x1080", "i"),
        newRung("1080p30", 6000000, "hev1.1.6.L120.90", "1920x1080", "f"), kAudioOnly };
    ScriptedServer server;
    server.master(200, signedMaster(rungs, "m1"));
    std::reverse(rungs.begin(), rungs.end());
    server.master(200, signedMaster(rungs, "m2"));
    std::string empty = "#EXTM3U\n#EXT-X-TARGETDURATION:6\n#EXT-X-MEDIA-SEQUENCE:112\n";
    server.media(200, window(100, 111, "s1"));
    for (int poll = 0; poll < 3; ++poll)
        server.media(200, empty);
    server.media(200, window(104, 115, "s2"));
    Collector collector;
    std::string played = playScripted(server, collector, 8);
    check(collector.failureText().empty() && !collector.done, "no failure, still going");
    check(server.count("master") == 2, "the master asked once more");
    check(collector.names == "720p60 480p audio_only ", "the list the client heard: H.264 and landscape, audio last");
    check(collector.summary == "4 of 7 left out: 2 hevc, 1 av1, 1 portrait" && collector.summaries == 1, "the filtered line once, for the first master");
    check(server.count("a/media.m3u8?sig=m2") >= 1 && !server.count("d/media") && !server.count("e/media"),
        "the 720p60 goes on with its new URL, nothing filtered fetched");
    check(played == "109D 110 111 112 113 114 115 ", "on from where it was");
    printf("  %s\n", played.c_str());
}

Response segmentCame(size_t bytes, double firstByte, double total)
{
    Response response;
    response.status = 200;
    response.body.resize(bytes);
    response.firstByte = firstByte;
    response.total = total;
    return response;
}

void throughput()
{
    printf("throughput\n");
    Throughput segments;
    check(!segments.known() && !segments.carries(1, 1), "knows nothing before a segment");
    // 575 KB after 50 ms, over 1.95 s: 2.36 Mbit/s.
    segments.add(segmentCame(575000, 0.05, 2), 2);
    check(std::fabs(segments.estimate() - 2.359e6) < 1e3 && std::fabs(segments.wait() - 0.05) < 1e-9, "the first segment sets it");
    check(!segments.carries(3.4e6, 0.85) && segments.carries(1.4e6, 0.85), "720p60 doesn't fit in 85% of a segment, 480p does");
    for (int count = 0; count < 20; ++count)
        segments.add(segmentCame(2500000, 0.05, 1.05), 2);
    check(segments.estimate() > 18.5e6 && segments.estimate() < 20e6, "twenty at 20 Mbit/s bring it up near that");
    segments.add(segmentCame(1250000, 0.05, 1.05), 2);
    check(segments.estimate() > 14e6 && segments.estimate() < 16e6, "one at 10 Mbit/s takes it halfway down");
    segments.add(segmentCame(850000, 0.05, 3.05), 2);
    check(std::fabs(segments.estimate() - 2.267e6) < 1e3, "one slower than real time takes it straight down");
    segments.add(segmentCame(1250000, 0.05, 1.05), 2);
    check(segments.estimate() > 5e6 && segments.estimate() < 7e6, "and it climbs back through the average");
    // Everything at once after the first byte counts as 50 ms.
    segments.add(segmentCame(62500, 0.1, 0.1), 2);
    check(segments.estimate() < 11e6, "a body that comes at once doesn't count as no time");

    Throughput handshakes;
    Response first = segmentCame(500000, 0.4, 1.4);
    first.newConnection = true;
    first.connect = 0.1;
    first.tls = 0.35;
    handshakes.add(first, 2);
    check(std::fabs(handshakes.wait() - 0.05) < 1e-9, "a new connection's handshakes stay out of the wait");
}

// On its own the stream takes what the connection carries: 720p60 while it knows nothing, 480p
// once a segment came at 2.3 Mbit/s, 720p60 again after seven at 30 Mbit/s, and 480p right after
// one that took longer to come than it lasts. A 0.5 s 480p segment at 30 Mbit/s takes less than
// Throughput's shortest transfer, so it counts as 13 Mbit/s, which is why it takes seven. The next
// start begins where the connection left off, and a variant asked for stays whatever the connection
// does. The live window starts three back from 100, at 98, and each start plays 14 segments.
void throughputPicking()
{
    printf("picking by throughput\n");
    FakeServer server;
    server.setRate(98, 2.3e6);
    server.setRate(101, 30e6);
    server.setRate(109, 2.3e6);
    Collector collector;
    collector.limit = 14;
    HlsStream stream(server, collector, 100, 720);
    auto play = [&](int variant) {
        {
            std::lock_guard<std::mutex> locker(collector.lock);
            collector.got.clear();
            collector.counted = 0;
        }
        collector.picks.clear();
        collector.done = false;
        stream.start("https://fake/master.m3u8", 0, variant);
        for (int wait = 0; wait < 80 && !collector.done; ++wait)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        stream.stop();
        std::string played;
        std::lock_guard<std::mutex> locker(collector.lock);
        for (auto& chunk : collector.got) {
            if (!chunk.init)
                played += chunk.body[0];
        }
        return played;
    };

    std::string played = play(-1);
    check(collector.done && collector.failureText().empty(), "14 segments, no failure");
    check(played == "abbbbbbbbbaabb", "720p60, 480p at 2.3 Mbit/s, 720p60 after seven at 30, 480p after one too slow");
    check(collector.picks == "480p 720p60 480p ", "each switch told");
    check(stream.throughput() > 2.2e6 && stream.throughput() < 2.4e6, "the estimate ends at 2.3 Mbit/s");
    printf("  %s, %.2f Mbit/s\n", played.c_str(), stream.throughput() / 1e6);

    server.setRate(101, 2.3e6);
    played = play(-1);
    check(played == std::string(14, 'b') && collector.picks.empty(), "the next start begins at 480p and stays");
    played = play(0);
    check(played == std::string(14, 'a') && collector.picks.empty() && !stream.picking(), "720p60 asked for stays at 2.3 Mbit/s");
}

// gmtime_r, since the mid-roll runs build their windows on threads of their own.
std::string dateOf(double time)
{
    char date[32];
    time_t whole = static_cast<time_t>(time);
    struct tm parts;
    strftime(date, sizeof date, "%Y-%m-%dT%H:%M:%S", gmtime_r(&whole, &parts));
    char text[48];
    snprintf(text, sizeof text, "%s.%03dZ", date, static_cast<int>(std::lround((time - whole) * 1000)));
    return text;
}

// A broadcast the tests cut live windows from, a letter a segment from sequence first on: L live,
// A an ad's 0.5 s segment, E an ad's 0.1 s closing one. An ad runs from an A that doesn't follow
// an A to the next E, with a discontinuity in front of it and in front of the live after it.
struct Broadcast {
    struct Ad {
        size_t from;
        size_t to;
        int position;
        int length;
    };

    uint64_t first;
    std::string kinds;
    double start { 1790700000.018 };

    bool ad(size_t index) const { return kinds[index] != 'L'; }
    double duration(size_t index) const { return kinds[index] == 'E' ? 0.1 : 0.5; }
    double time(size_t index) const
    {
        double at = start;
        for (size_t before = 0; before < index; ++before)
            at += duration(before);
        return at;
    }
    bool discontinuity(size_t index) const
    {
        return index && (ad(index) != ad(index - 1) || (kinds[index] == 'A' && kinds[index - 1] == 'E'));
    }
    std::vector<Ad> ads() const
    {
        std::vector<Ad> list;
        size_t podStart = 0;
        for (size_t index = 0; index < kinds.size(); ++index) {
            if (kinds[index] == 'A' && (!index || kinds[index - 1] != 'A')) {
                if (!index || kinds[index - 1] == 'L')
                    podStart = list.size();
                list.push_back({ index, index, static_cast<int>(list.size() - podStart), 0 });
            }
            if (kinds[index] == 'E' && !list.empty())
                list.back().to = index;
        }
        for (size_t at = 0; at < list.size();) {
            size_t end = at;
            while (end + 1 < list.size() && list[end + 1].position)
                ++end;
            for (size_t index = at; index <= end; ++index)
                list[index].length = static_cast<int>(end - at + 1);
            at = end + 1;
        }
        return list;
    }

    // Segments from to to, numbered shift off the broadcast's own sequences, with head after
    // MEDIA-SEQUENCE, EXT-X-TWITCH-LIVE-SEQUENCE:liveSequence in front of liveAt when liveAt isn't
    // 0, and a cue for each ad it lists. A segment's URI keeps the broadcast's sequence, so one
    // renumbered is the same file.
    std::string window(uint64_t from, uint64_t to, const std::string& head = "", int64_t shift = 0, uint64_t liveAt = 0,
        int64_t liveSequence = 0) const
    {
        std::string text = "#EXTM3U\n#EXT-X-VERSION:3\n#EXT-X-TARGETDURATION:1\n#EXT-X-MEDIA-SEQUENCE:"
            + std::to_string(static_cast<int64_t>(from) + shift) + "\n" + head;
        for (auto& ad : ads()) {
            if (first + ad.to < from || first + ad.from > to)
                continue;
            char length[16];
            snprintf(length, sizeof length, "%.3f", time(ad.to) + duration(ad.to) - time(ad.from));
            text += stitchedAd("stitched-ad-" + std::to_string(first + ad.from), dateOf(time(ad.from)), length, "MIDROLL", ad.position, ad.length);
        }
        std::string sig = std::to_string(from) + "-" + std::to_string(to);
        for (uint64_t sequence = from; sequence <= to; ++sequence) {
            size_t index = sequence - first;
            if (discontinuity(index))
                text += "#EXT-X-DISCONTINUITY\n";
            if (liveAt && sequence == liveAt)
                text += "#EXT-X-TWITCH-LIVE-SEQUENCE:" + std::to_string(liveSequence) + "\n";
            text += "#EXT-X-PROGRAM-DATE-TIME:" + dateOf(time(index)) + "\n#EXTINF:" + (kinds[index] == 'E' ? "0.100," : "0.500,")
                + (ad(index) ? "Amazon|1000000000001" : "live") + "\nseg-" + std::to_string(sequence) + ".ts?sig=" + sig + "\n";
        }
        return text + "#EXT-X-TWITCH-PREFETCH:https://live/prefetch.ts?sig=" + sig + "\n";
    }
};

// Each segment handed as its sequence, then D after a discontinuity, S for an ad's first segment
// or A for the rest of one, and /1 when it came from variant 1.
std::string adPlayed(Collector& collector)
{
    std::string played;
    std::lock_guard<std::mutex> locker(collector.lock);
    for (auto& chunk : collector.got) {
        if (chunk.init)
            continue;
        played += std::to_string(chunk.sequence) + (chunk.discontinuity ? "D" : "") + (chunk.adStart ? "S" : chunk.ad ? "A" : "")
            + (chunk.variant ? "/" + std::to_string(chunk.variant) : "") + " ";
    }
    return played;
}

// The broadcast's sequences in the bodies handed, which the scripted server makes from their URIs.
std::string bodiesPlayed(Collector& collector)
{
    std::string played;
    std::lock_guard<std::mutex> locker(collector.lock);
    for (auto& chunk : collector.got) {
        size_t at = chunk.body.find("seg-");
        if (!chunk.init && at != std::string::npos)
            played += chunk.body.substr(at + 4, chunk.body.find('.', at) - at - 4) + " ";
    }
    return played;
}

std::string numbers(uint64_t from, uint64_t to)
{
    std::string list;
    for (uint64_t number = from; number <= to; ++number)
        list += std::to_string(number) + " ";
    return list;
}

// Where a live stream starts: where EXT-X-START says, else three back and then to the start of an
// ad that lands inside.
void adStarts()
{
    printf("ad starts\n");
    struct Case {
        const char* what;
        Broadcast broadcast;
        std::string head;
        uint64_t to;
        const char* expected;
        // Segments back, 0 for the stream's own pick.
        int back = 0;
    };
    const Case cases[] = {
        { "a pre-roll's EXT-X-START at 0 starts at its first segment, not three back", { 0, "AAAAAAAAAAAAAAAELLL" },
            "#EXT-X-START:TIME-OFFSET=0.000\n", 3, "0DS 1A 2A 3A " },
        { "three back inside a running ad: from its first listed segment", { 100, "LLLLLLAAAAAAAAAAAAAAAE" }, "", 110,
            "106DS 107A 108A 109A 110A " },
        { "inside a pod's second ad: from that ad's first segment, not the pod's", { 100, "LLAAAEAAAAAAAE" }, "", 111,
            "106DS 107A 108A 109A 110A 111A " },
        { "three back inside live stays three back", { 100, "LLAAAELLLLLL" }, "", 111, "109D 110 111 " },
        { "a negative EXT-X-START counts from the end", { 100, "LLLLLLLLLLLL" }, "#EXT-X-START:TIME-OFFSET=-2.2\n", 111,
            "107D 108 109 110 111 " },
        { "two back inside a running ad: from its first listed segment", { 100, "LLLLLLAAAAAAAAAAAAAAAE" }, "", 110,
            "106DS 107A 108A 109A 110A ", 2 },
        { "two back on an ad's closing segment: from that ad's first", { 100, "LLLLLAAAAAEL" }, "", 111,
            "105DS 106A 107A 108A 109A 110A 111D ", 2 },
        { "two back inside live stays two back", { 100, "LLAAAELLLLLL" }, "", 111, "110D 111 ", 2 },
    };
    for (auto& test : cases) {
        ScriptedServer server;
        server.master(200, liveMaster("m1"));
        server.media(200, test.broadcast.window(test.broadcast.first, test.to, test.head));
        Collector collector;
        int back = test.back;
        playScripted(server, collector, 3, test.to, [back](HlsStream& stream) { stream.setLiveStart(back); });
        std::string played = adPlayed(collector);
        check(collector.failureText().empty() && played == test.expected, test.what);
        printf("  %s\n", played.c_str());
    }
}

// A mid-roll's window: live slides off the front until the pod's first segment, which stays at the
// front while the window grows to peak segments, and then it collapses back to 15.
void midrollWindow(int pod, uint64_t peak, std::string& played, std::string& bodies, size_t& largest, bool& once)
{
    std::string kinds(15, 'L');
    for (int ad = 0; ad < pod; ++ad)
        kinds += std::string(15, 'A') + "E";
    kinds += std::string(peak - 16 * pod + 6, 'L');
    Broadcast broadcast { 100, kinds };
    uint64_t adFirst = 115;
    uint64_t end = 100 + kinds.size() - 1;
    std::vector<uint64_t> newest;
    for (uint64_t at = 114; at <= end; at += 6)
        newest.push_back(at);
    newest.push_back(adFirst + peak - 1);
    newest.push_back(end);
    std::sort(newest.begin(), newest.end());
    newest.erase(std::unique(newest.begin(), newest.end()), newest.end());
    ScriptedServer server;
    server.master(200, liveMaster("m1"));
    largest = 0;
    for (uint64_t at : newest) {
        uint64_t front = at - 14;
        if (at >= adFirst && at - adFirst + 1 <= peak)
            front = std::min(front, adFirst);
        largest = std::max<size_t>(largest, at - front + 1);
        server.media(200, broadcast.window(front, at));
    }
    Collector collector;
    playScripted(server, collector, 30, end);
    played = adPlayed(collector);
    bodies = bodiesPlayed(collector);
    once = true;
    for (uint64_t sequence = 112; sequence <= end; ++sequence)
        once = once && server.count("/seg-" + std::to_string(sequence) + ".ts") == 1;
}

void midrollWindows()
{
    printf("mid-roll windows\n");
    struct Run {
        int pod;
        uint64_t peak;
        std::string played;
        std::string bodies;
        size_t largest;
        bool once;
    };
    Run runs[] = { { 2, 33, "", "", 0, false }, { 6, 111, "", "", 0, false } };
    std::vector<std::thread> threads;
    for (auto& run : runs)
        threads.emplace_back([&run] { midrollWindow(run.pod, run.peak, run.played, run.bodies, run.largest, run.once); });
    for (auto& thread : threads)
        thread.join();
    for (auto& run : runs) {
        uint64_t end = 100 + 15 + 16 * run.pod + (run.peak - 16 * run.pod + 6) - 1;
        std::string expected = "112D 113 114 ";
        for (int ad = 0; ad < run.pod; ++ad) {
            uint64_t adFirst = 115 + 16 * ad;
            expected += std::to_string(adFirst) + "DS ";
            for (uint64_t sequence = adFirst + 1; sequence < adFirst + 16; ++sequence)
                expected += std::to_string(sequence) + "A ";
        }
        uint64_t liveFirst = 115 + 16 * run.pod;
        expected += std::to_string(liveFirst) + "D " + numbers(liveFirst + 1, end);
        std::string what = "a pod of " + std::to_string(run.pod) + ", window up to " + std::to_string(run.largest) + ": every segment once, in order";
        check(run.largest == run.peak && run.played == expected, what.c_str());
        check(run.bodies == numbers(112, end) && run.once, "  each fetched once, none skipped");
        printf("  %zu segments handed\n", std::count(run.played.begin(), run.played.end(), ' '));
        if (run.played != expected)
            printf("  %s\n", run.played.c_str());
    }
}

// After a mid-roll the broadcast's EXT-X-TWITCH-LIVE-SEQUENCE sits 2 below the session's numbers,
// and then the session switches to the broadcast's.
void renumberedAfterPod()
{
    printf("renumbered after a pod\n");
    Broadcast broadcast { 0, "LLLLLLAAAEAAAELLLLLLLLLLLL" };
    ScriptedServer server;
    server.master(200, liveMaster("m1"));
    server.media(200, broadcast.window(0, 5, "", 0, 0, 0));
    server.media(200, broadcast.window(2, 13, "", 0, 2, 2));
    server.media(200, broadcast.window(4, 16, "", 0, 14, 12));
    server.media(200, broadcast.window(7, 19, "", 0, 14, 12));
    server.media(200, broadcast.window(10, 23, "", -2, 10, 8));
    server.media(200, broadcast.window(12, 25, "", -2, 12, 10));
    Collector collector;
    playScripted(server, collector, 8, 23);
    std::string bodies = bodiesPlayed(collector);
    std::string played = adPlayed(collector);
    check(collector.failureText().empty() && bodies == numbers(3, 25), "every segment once across the switch, none skipped");
    check(played.find("18 19 20 21 22 23 ") != std::string::npos && played.find("18D") == std::string::npos,
        "on from the broadcast's 18 with no discontinuity");
    printf("  %s\n", played.c_str());

    // The same with real dates and no LIVE-SEQUENCE, fallen out of the window: three back, as ever.
    Broadcast plain { 100, std::string(60, 'L') };
    ScriptedServer behind;
    behind.master(200, liveMaster("m1"));
    behind.media(200, plain.window(100, 111));
    behind.media(200, plain.window(130, 141));
    Collector late;
    played = playScripted(behind, late, 3, 141);
    check(played == "109D 110 111 139D 140 141 ", "fell out of a window with dates in it: three back from the newest");
}

std::string readText(const std::string& path)
{
    std::ifstream file(path, std::ios::binary);
    std::stringstream all;
    all << file.rdbuf();
    return all.str();
}

std::string twoRungs()
{
    return "#EXTM3U\n#EXT-X-MEDIA:TYPE=VIDEO,GROUP-ID=\"720p60\",NAME=\"720p60\"\n"
           "#EXT-X-STREAM-INF:BANDWIDTH=3000000,RESOLUTION=1280x720,VIDEO=\"720p60\",FRAME-RATE=60.000\n"
           "a/media.m3u8\n"
           "#EXT-X-MEDIA:TYPE=VIDEO,GROUP-ID=\"480p30\",NAME=\"480p\"\n"
           "#EXT-X-STREAM-INF:BANDWIDTH=1300000,RESOLUTION=852x480,VIDEO=\"480p30\",FRAME-RATE=30.000\n"
           "b/media.m3u8\n";
}

// The stitched-ad fixtures' playlists, one a load in their order, and their segments' bytes.
void adFixtures(const std::string& folder)
{
    printf("ad fixtures\n");
    struct Run {
        const char* name;
        int playlists;
        uint64_t until;
        bool noLiveSequence;
        bool twoRungs;
        int variantOnAd;
        double segmentTime;
        ScriptedServer server;
        Collector collector;
        std::string played;
    };
    Run runs[] = {
        { "ts-preroll", 3, 2, false, false, -2, 0, { }, { }, "" },
        { "fmp4-preroll", 6, 11867, false, false, -2, 0, { }, { }, "" },
        { "fmp4-preroll", 6, 11867, true, false, -2, 0, { }, { }, "" },
        { "ts-midroll-source", 8, 5, false, false, -2, 0, { }, { }, "" },
        { "ts-midroll-source", 8, 5, false, true, 1, 0, { }, { }, "" },
        { "ts-midroll-source", 8, 5, false, true, -2, 3, { }, { }, "" },
    };
    std::vector<std::thread> threads;
    for (auto& run : runs) {
        run.server.master(200, run.twoRungs ? twoRungs() : liveMaster("m1"));
        run.server.files(folder);
        run.server.segmentTime(run.segmentTime);
        for (int index = 0; index < run.playlists; ++index) {
            char name[64];
            snprintf(name, sizeof name, "/%s-%02d.m3u8", run.name, index);
            std::string text = readText(folder + name);
            if (run.noLiveSequence) {
                std::string kept;
                std::istringstream lines(text);
                for (std::string line; std::getline(lines, line);) {
                    if (line.rfind("#EXT-X-TWITCH-LIVE-SEQUENCE", 0))
                        kept += line + "\n";
                }
                text = kept;
            }
            run.server.media(text.empty() ? 404 : 200, text);
        }
        run.collector.variantOnAd = run.variantOnAd;
        threads.emplace_back([&run] { run.played = playScripted(run.server, run.collector, 20, run.until); });
    }
    for (auto& thread : threads)
        thread.join();

    auto& tsPreroll = runs[0];
    std::string played = adPlayed(tsPreroll.collector);
    check(tsPreroll.collector.failureText().empty() && played == "0DS 1A 2D ", "TS pre-roll: from its first segment, the ad whole, then live");
    printf("  %s\n", played.c_str());
    {
        std::lock_guard<std::mutex> locker(tsPreroll.collector.lock);
        auto& got = tsPreroll.collector.got;
        check(got.size() == 3 && got[0].cue.rollType == "PREROLL" && got[0].cue.podLength == 1 && near(got[0].cue.duration, 2.235),
            "its cue on the first segment");
        check(got.size() == 3 && near(got[2].programTime, Hls::parseDate("2026-01-01T00:00:02.873Z")) && got[2].cue.id.empty(),
            "live's program date, and no cue");
    }

    for (int index = 1; index <= 2; ++index) {
        auto& run = runs[index];
        played = adPlayed(run.collector);
        size_t inits = 0;
        bool distinct = true;
        {
            std::lock_guard<std::mutex> locker(run.collector.lock);
            auto& got = run.collector.got;
            for (size_t at = 0; at < got.size(); ++at) {
                inits += got[at].init;
                for (size_t other = 0; other < at; ++other)
                    distinct = distinct && (got[other].init || got[at].init || got[other].body != got[at].body);
            }
        }
        check(run.collector.failureText().empty() && played == "0DS 1A 2D 3 11867 " && inits == 2,
            index == 1 ? "fMP4 pre-roll: the switch to the broadcast's numbers carries on by LIVE-SEQUENCE, no discontinuity"
                       : "fMP4 pre-roll without LIVE-SEQUENCE: carries on by program date, no discontinuity");
        check(distinct, "  no segment's bytes handed twice");
        size_t fetched = run.server.count("fmp4-preroll-3.mp4");
        check(index == 1 ? fetched == 1 : fetched == 2,
            index == 1 ? "  11866, 3 again, never fetched" : "  11866 fetched and left out, since it's 3 again");
        printf("  %s\n", played.c_str());
    }

    auto& midroll = runs[3];
    played = adPlayed(midroll.collector);
    check(midroll.collector.failureText().empty() && played == "0D 1DS 2A 3DS 4A 5D ", "TS mid-roll pod of 2: each ad starts, live after");
    {
        std::lock_guard<std::mutex> locker(midroll.collector.lock);
        auto& got = midroll.collector.got;
        check(got.size() == 6 && got[1].cue.podPosition == 0 && got[3].cue.podPosition == 1 && got[3].cue.podLength == 2,
            "each ad's cue with its pod position");
    }
    printf("  %s\n", played.c_str());

    auto& asked = runs[4];
    played = adPlayed(asked.collector);
    check(asked.collector.failureText().empty() && played == "0D 1DS 2A 3DS 4A 5D/1 ", "480p asked for during the break lands on the first live segment");
    printf("  %s\n", played.c_str());

    auto& slow = runs[5];
    played = adPlayed(slow.collector);
    auto log = slow.server.log();
    size_t lastLive = 0;
    size_t firstLow = log.size();
    for (size_t at = 0; at < log.size(); ++at) {
        if (log[at].url.find("ts-midroll-source-5.ts") != std::string::npos)
            lastLive = at;
        if (log[at].url.find("/b/media.m3u8") != std::string::npos)
            firstLow = std::min(firstLow, at);
    }
    check(slow.collector.failureText().empty() && played == "0D 1DS 2A 3DS 4A 5D " && slow.collector.picks == "480p ",
        "slow segments: the stream's own pick waits out the break");
    check(lastLive && firstLow > lastLive, "  and moves to 480p only after the first live segment");
    printf("  %s picks %s\n", played.c_str(), slow.collector.picks.c_str());
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 2) {
        fprintf(stderr, "hls-test <captures folder> | --tags [ad fixtures folder]\n");
        return 2;
    }
    std::string fixtures = argc > 2 ? argv[2] : "media/test/fixtures/ads";
    auto ads = [&] {
        adStarts();
        midrollWindows();
        renumberedAfterPod();
        adFixtures(fixtures);
    };
    if (std::string(argv[1]) == "--tags") {
        segmentStrings();
        invalidDurations();
        liveTags();
        adTags();
        datesAndGaps();
        safeAttributes();
        retryRule();
        linkRetries();
        cutRetries();
        segmentBackoff();
        fetchLimits();
        cutTransfer();
        overLimit();
        tooManyRequests();
        variantRenewal();
        liveAudioRecovers();
        liveCuts();
        primedAnswers();
        primedRedirect();
        primedRenewal();
        initRanges();
        redirectedMaster();
        edgeCushions();
        decoderLadder();
        ads();
        printf(failures ? "%d FAILED\n" : "all passed\n", failures);
        return failures ? 1 : 0;
    }
    parsing(argv[1]);
    liveStream();
    failingMaster();
    liveTags();
    adTags();
    datesAndGaps();
    safeAttributes();
    initRanges();
    playlistUrls();
    resignedUrls();
    sequenceJumps();
    liveEnds();
    liveReconnects();
    liveAudioRecovers();
    liveCuts();
    liveStartDepth();
    edgeCushions();
    playable();
    codecs();
    variantFilters();
    portraitRenditions();
    decoderLadder();
    filteredReask();
    throughput();
    throughputPicking();
    ads();
    printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
