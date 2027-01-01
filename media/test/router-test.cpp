// Mac checks for the Router, with no network: a fake fetcher serves playlists written out below,
// and FakeBackend stands in for the live and VOD backends, so each check reads which one got made
// and what it was asked.
//   router-test

#include "AudioTap.h"
#include "FakeBackend.h"
#include "Fetcher.h"
#include "Router.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <map>
#include <mutex>
#include <set>
#include <thread>

using namespace Media;
using State = Biscotti::Player::State;

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

const std::string kBase = "https://video.example/hls/";

const std::string kMaster = "#EXTM3U\n"
                            "#EXT-X-STREAM-INF:BANDWIDTH=6000000,RESOLUTION=1280x720,CODECS=\"avc1.4D401F,mp4a.40.2\",FRAME-RATE=60.000\n"
                            "720p60/index.m3u8\n"
                            "#EXT-X-STREAM-INF:BANDWIDTH=160000,CODECS=\"mp4a.40.2\"\n"
                            "audio_only/index.m3u8\n";

// The first variant is HEVC, which the console's decoder doesn't take, the second H.264.
const std::string kMixedMaster = "#EXTM3U\n"
                                 "#EXT-X-STREAM-INF:BANDWIDTH=9000000,RESOLUTION=1920x1080,CODECS=\"hvc1.1.2.L123.B0,mp4a.40.2\"\n"
                                 "1080p60-hevc/index.m3u8\n"
                                 "#EXT-X-STREAM-INF:BANDWIDTH=160000,CODECS=\"mp4a.40.2\"\n"
                                 "audio_only/index.m3u8\n"
                                 "#EXT-X-STREAM-INF:BANDWIDTH=3000000,RESOLUTION=1280x720,CODECS=\"avc1.4D401F,mp4a.40.2\"\n"
                                 "720p60/index.m3u8\n";

const std::string kNoAvcMaster = "#EXTM3U\n"
                                 "#EXT-X-STREAM-INF:BANDWIDTH=160000,CODECS=\"mp4a.40.2\"\n"
                                 "audio_only/index.m3u8\n"
                                 "#EXT-X-STREAM-INF:BANDWIDTH=9000000,RESOLUTION=1920x1080,CODECS=\"av01.0.08M.08,mp4a.40.2\"\n"
                                 "1080p60-av1/index.m3u8\n";

std::string media(const char* extra, const char* tail = "")
{
    std::string text = "#EXTM3U\n#EXT-X-VERSION:3\n#EXT-X-TARGETDURATION:2\n#EXT-X-MEDIA-SEQUENCE:100\n";
    text += extra;
    for (int index = 100; index < 103; ++index)
        text += "#EXTINF:2.000,\nseg" + std::to_string(index) + ".ts\n";
    return text + tail;
}

const std::string kLive = media("");
const std::string kVod = media("#EXT-X-PLAYLIST-TYPE:VOD\n", "#EXT-X-ENDLIST\n");
const std::string kEvent = media("#EXT-X-PLAYLIST-TYPE:EVENT\n");
const std::string kEventEnded = media("#EXT-X-PLAYLIST-TYPE:EVENT\n", "#EXT-X-ENDLIST\n");

Response answer(int status, const std::string& body, const std::string& error = { })
{
    Response response;
    response.status = status;
    response.body.assign(body.begin(), body.end());
    response.error = error;
    return response;
}

// A 200 that stalled after its headers, the way CurlFetcher answers one: not complete, an error
// and no body.
Response stalled()
{
    Response response = answer(200, "", "Operation too slow. Less than 1 bytes/sec transferred the last 5 seconds");
    response.complete = false;
    return response;
}

// Answers from a table. A held URL doesn't answer until it's let go or the caller stops.
class FakeFetcher final : public Fetcher {
public:
    Response getLimited(const std::string& url, const Limits& limits, const std::atomic<bool>& stop) override
    {
        if (limits.maxBody == Hls::kPlaylistLimits.maxBody && limits.totalSeconds == Hls::kPlaylistLimits.totalSeconds)
            ++limited;
        return get(url, stop);
    }

    std::atomic<unsigned> limited { 0 };

    Response get(const std::string& url, const std::atomic<bool>& stop) override
    {
        std::unique_lock<std::mutex> locker(m_lock);
        m_asked.push_back(url);
        m_changed.notify_all();
        while (m_held.count(url) && !stop)
            m_changed.wait_for(locker, std::chrono::milliseconds(2));
        if (stop) {
            m_stopped.push_back(url);
            return Response();
        }
        auto found = m_answers.find(url);
        return found == m_answers.end() ? answer(404, "not here") : found->second;
    }

    void serve(const std::string& url, const Response& response)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_answers[url] = response;
    }

    void serve(const std::string& url, const std::string& body) { serve(url, answer(200, body)); }

    void hold(const std::string& url)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_held.insert(url);
    }

    void release(const std::string& url)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_held.erase(url);
        m_changed.notify_all();
    }

    bool waitAsked(const std::string& url)
    {
        std::unique_lock<std::mutex> locker(m_lock);
        return m_changed.wait_for(locker, std::chrono::seconds(2),
            [&] { return std::count(m_asked.begin(), m_asked.end(), url) > 0; });
    }

    std::vector<std::string> asked()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_asked;
    }

    std::vector<std::string> stopped()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_stopped;
    }

private:
    std::mutex m_lock;
    std::condition_variable m_changed;
    std::map<std::string, Response> m_answers;
    std::set<std::string> m_held;
    std::vector<std::string> m_asked;
    std::vector<std::string> m_stopped;
};

// A Router over a fake fetcher, with both factories writing into one record.
struct Rig {
    FakeFetcher* fetcher;
    FakeBackend::Record record;
    // The Router's log lines, which come on the thread that calls it.
    std::vector<std::string> lines;
    Router router;

    // withLive false leaves the live factory out, the way an <audio> element's Router has it.
    explicit Rig(bool withLive = true)
        : fetcher(new FakeFetcher)
        , router(std::unique_ptr<Fetcher>(fetcher),
              withLive ? Router::Factory([this] { return std::make_unique<FakeBackend>("live", record); }) : Router::Factory(),
              [this] { return std::make_unique<FakeBackend>("vod", record); },
              [this](const std::string& line) { lines.push_back(line); })
    {
    }

    // Asks for status the way the page does until the load isn't Loading any more.
    Biscotti::Player::Status settle()
    {
        auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        for (;;) {
            auto status = router.status();
            if (status.state != State::Loading || std::chrono::steady_clock::now() > until)
                return status;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    bool called(const std::string& call) const
    {
        return std::find(record.calls.begin(), record.calls.end(), call) != record.calls.end();
    }

    size_t index(const std::string& call) const
    {
        return std::find(record.calls.begin(), record.calls.end(), call) - record.calls.begin();
    }
};

void live()
{
    printf("live\n");
    Rig rig;
    rig.fetcher->serve(kBase + "live.m3u8", kMaster);
    rig.fetcher->serve(kBase + "720p60/index.m3u8", kLive);
    rig.fetcher->hold(kBase + "live.m3u8");
    rig.router.load(kBase + "live.m3u8", 0);
    check(rig.router.status().state == State::Loading, "Loading while the probe runs");
    check(rig.fetcher->waitAsked(kBase + "live.m3u8"), "the master fetched off the calling thread");
    rig.fetcher->release(kBase + "live.m3u8");
    auto status = rig.settle();
    check(rig.router.route() == Router::Route::Live, "goes to the live backend");
    check(rig.called("live load " + kBase + "live.m3u8 0 probed"), "the backend loads the URL with the probe");
    check(!rig.called("vod made"), "no VOD backend made");
    check(rig.fetcher->asked().size() == 2, "master and media playlist fetched once each");
    check(rig.fetcher->limited == 2, "both probes use the playlist size and time limits");
    auto& probe = rig.record.probe;
    check(probe.hls && probe.live && probe.master == kMaster && probe.media == kLive, "the probe carries both playlists");
    check(probe.variant == 0 && probe.mediaUrl == kBase + "720p60/index.m3u8" && probe.variants.size() == 2,
        "and the variant they came from");
    check(probe.playlist.segments.size() == 3 && probe.playlist.firstSequence == 100, "and the parsed playlist");
    check(status.state == State::Ready && std::isinf(status.duration), "status comes from the backend");
}

// A master and media playlist that redirect: the probe says where each answered from, so the
// backend resolves their relative URLs the same way.
void redirected()
{
    printf("redirected playlists\n");
    Rig rig;
    Response master = answer(200, kMaster);
    master.url = "https://cdn.example/a/live.m3u8";
    Response media = answer(200, kLive);
    media.url = "https://edge.example/b/index.m3u8";
    rig.fetcher->serve(kBase + "live.m3u8", master);
    rig.fetcher->serve("https://cdn.example/a/720p60/index.m3u8", media);
    rig.router.load(kBase + "live.m3u8", 0);
    rig.settle();
    auto& probe = rig.record.probe;
    check(probe.mediaUrl == "https://cdn.example/a/720p60/index.m3u8", "the variant resolves against where the master answered from");
    check(probe.masterFrom == "https://cdn.example/a/live.m3u8" && probe.mediaFrom == "https://edge.example/b/index.m3u8",
        "and the probe carries both answered URLs");
    check(probe.playlist.segments.size() == 3 && probe.playlist.segments[0].uri == "https://edge.example/b/seg100.ts",
        "segments resolve against where the media playlist answered from");
}

void liveWithoutLiveBackend()
{
    printf("live with no live factory\n");
    Rig rig(false);
    rig.fetcher->serve(kBase + "live.m3u8", kMaster);
    rig.fetcher->serve(kBase + "720p60/index.m3u8", kLive);
    rig.router.load(kBase + "live.m3u8", 0);
    rig.settle();
    check(rig.router.route() == Router::Route::Vod, "goes to the VOD backend");
    check(rig.called("vod load " + kBase + "live.m3u8 0 probed"), "which loads it with the probe");
    check(rig.record.probe.live, "still told it's live");
    check(!rig.lines.empty() && rig.lines.back().find("-> vod (live playlist, avc1, no live backend)") != std::string::npos,
        "and the log says why");
}

void vod()
{
    printf("VOD\n");
    Rig rig;
    rig.fetcher->serve(kBase + "vod.m3u8", kMaster);
    rig.fetcher->serve(kBase + "720p60/index.m3u8", kVod);
    rig.router.load(kBase + "vod.m3u8", 12.5);
    auto status = rig.settle();
    check(rig.router.route() == Router::Route::Vod, "ENDLIST goes to the VOD backend");
    check(rig.called("vod load " + kBase + "vod.m3u8 12.5 probed"), "with the start time");
    check(!rig.called("live made"), "no live backend made");
    check(rig.record.probe.playlist.ended && !rig.record.probe.live, "the probe says it ended");
    check(status.duration == 6 && status.currentTime == 12.5, "status comes from the backend");
}

void event()
{
    printf("EVENT\n");
    Rig rig;
    rig.fetcher->serve(kBase + "event.m3u8", kMaster);
    rig.fetcher->serve(kBase + "720p60/index.m3u8", kEvent);
    rig.router.load(kBase + "event.m3u8", 0);
    rig.settle();
    check(rig.router.route() == Router::Route::Vod, "an EVENT playlist goes to the VOD backend");
    check(rig.record.probe.playlist.event && !rig.record.probe.playlist.ended, "the probe says EVENT, not ended");
}

void eventThatEnds()
{
    printf("EVENT that ends\n");
    Rig rig;
    rig.fetcher->serve(kBase + "event.m3u8", kMaster);
    rig.fetcher->serve(kBase + "720p60/index.m3u8", kEvent);
    rig.router.load(kBase + "event.m3u8", 0);
    rig.settle();
    rig.fetcher->serve(kBase + "720p60/index.m3u8", kEventEnded);
    for (int poll = 0; poll < 20; ++poll) {
        rig.router.status();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    check(rig.router.route() == Router::Route::Vod, "stays on the VOD backend once it gains ENDLIST");
    check(rig.fetcher->asked().size() == 2, "the Router doesn't fetch again; reloads are the backend's");
    check(std::count(rig.record.calls.begin(), rig.record.calls.end(), "vod made") == 1, "one backend made");
}

// The live backend plays live only, so nothing with ENDLIST or PLAYLIST-TYPE reaches it, behind a
// master or bare.
void neverLive()
{
    printf("never live\n");
    const std::pair<const char*, std::string> shapes[] = {
        { "ENDLIST", media("", "#EXT-X-ENDLIST\n") },
        { "VOD", kVod },
        { "EVENT", kEvent },
        { "EVENT with ENDLIST", kEventEnded },
    };
    bool none = true;
    for (auto& [name, playlist] : shapes) {
        for (bool bare : { false, true }) {
            Rig rig;
            if (bare)
                rig.fetcher->serve(kBase + "720p60/index.m3u8", playlist);
            else {
                rig.fetcher->serve(kBase + "any.m3u8", kMaster);
                rig.fetcher->serve(kBase + "720p60/index.m3u8", playlist);
            }
            rig.router.load(bare ? kBase + "720p60/index.m3u8" : kBase + "any.m3u8", 0);
            rig.settle();
            bool vod = rig.router.route() == Router::Route::Vod && !rig.called("live made");
            if (!vod)
                printf("  %s%s went live\n", name, bare ? " bare" : "");
            none = none && vod;
        }
    }
    check(none, "ENDLIST, VOD, EVENT and EVENT with ENDLIST all go to the VOD backend, with or without a master");
}

void file()
{
    printf("a file\n");
    Rig rig;
    rig.router.load("https://clips.example/clip.mp4?sig=abc", 3);
    rig.settle();
    check(rig.router.route() == Router::Route::Vod, "a URL that isn't HLS goes to the VOD backend");
    check(rig.fetcher->asked().empty(), "without a fetch");
    check(rig.called("vod load https://clips.example/clip.mp4?sig=abc 3 probed") && !rig.record.probe.hls,
        "with a probe that says it isn't HLS");

    Rig upper;
    upper.fetcher->serve(kBase + "LIVE.M3U8?token=x", kMaster);
    upper.fetcher->serve(kBase + "720p60/index.m3u8", kLive);
    upper.router.load(kBase + "LIVE.M3U8?token=x", 0);
    upper.settle();
    check(upper.router.route() == Router::Route::Live, ".M3U8 with a query is HLS too");
}

void mixedMaster()
{
    printf("a master whose variants disagree\n");
    Rig rig;
    rig.fetcher->serve(kBase + "mixed.m3u8", kMixedMaster);
    rig.fetcher->serve(kBase + "1080p60-hevc/index.m3u8", kLive);
    rig.fetcher->serve(kBase + "720p60/index.m3u8", kLive);
    rig.router.load(kBase + "mixed.m3u8", 0);
    rig.settle();
    check(rig.router.route() == Router::Route::Live, "live with one avc1 variant goes live");
    auto asked = rig.fetcher->asked();
    check(asked.size() == 2 && asked[1] == kBase + "720p60/index.m3u8", "the avc1 variant's playlist is the one probed");
    check(rig.record.probe.variant == 2, "the probe names it by its place in the master");

    Rig none;
    none.fetcher->serve(kBase + "av1.m3u8", kNoAvcMaster);
    none.fetcher->serve(kBase + "1080p60-av1/index.m3u8", kLive);
    none.router.load(kBase + "av1.m3u8", 0);
    none.settle();
    check(none.router.route() == Router::Route::Vod, "live with no avc1 variant goes to VOD");
    asked = none.fetcher->asked();
    check(asked.size() == 2 && asked[1] == kBase + "1080p60-av1/index.m3u8", "probing the first variant with video");

    Rig bare;
    bare.fetcher->serve(kBase + "720p60/index.m3u8", kLive);
    bare.router.load(kBase + "720p60/index.m3u8", 0);
    bare.settle();
    check(bare.router.route() == Router::Route::Vod, "a bare live media playlist names no CODECS, so VOD");
    check(bare.fetcher->asked().size() == 1 && bare.record.probe.master.empty() && bare.record.probe.media == kLive,
        "fetched once and handed over");
}

// A live master whose audio comes from its own rendition playlist, and one with a muxed group entry.
const std::string kAltAudioMaster = "#EXTM3U\n"
                                    "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"aac\",NAME=\"English\",LANGUAGE=\"en\",DEFAULT=YES,URI=\"audio/en.m3u8\"\n"
                                    "#EXT-X-STREAM-INF:BANDWIDTH=3000000,RESOLUTION=1280x720,CODECS=\"avc1.4D401F,mp4a.40.2\",AUDIO=\"aac\"\n"
                                    "720p60/index.m3u8\n";
const std::string kMuxedGroupMaster = "#EXTM3U\n"
                                      "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"aac\",NAME=\"Main\",DEFAULT=YES\n"
                                      "#EXT-X-STREAM-INF:BANDWIDTH=3000000,RESOLUTION=1280x720,CODECS=\"avc1.4D401F,mp4a.40.2\",AUDIO=\"aac\"\n"
                                      "720p60/index.m3u8\n";

void vodOnlyLive()
{
    printf("live that only the VOD backend plays\n");
    Rig alt;
    alt.fetcher->serve(kBase + "alt.m3u8", kAltAudioMaster);
    alt.fetcher->serve(kBase + "720p60/index.m3u8", kLive);
    alt.router.load(kBase + "alt.m3u8", 0);
    alt.settle();
    check(alt.router.route() == Router::Route::Vod, "audio from a rendition playlist goes to VOD");
    check(alt.record.probe.live && alt.record.probe.vodOnly == "audio from a rendition playlist", "the probe says why");
    check(alt.fetcher->asked().size() == 2, "without fetching the rendition");
    check(!alt.lines.empty() && alt.lines.back().find("-> vod (live playlist, avc1, audio from a rendition playlist)") != std::string::npos,
        "and the log says so");

    Rig muxed;
    muxed.fetcher->serve(kBase + "muxed.m3u8", kMuxedGroupMaster);
    muxed.fetcher->serve(kBase + "720p60/index.m3u8", kLive);
    muxed.router.load(kBase + "muxed.m3u8", 0);
    muxed.settle();
    check(muxed.router.route() == Router::Route::Live && muxed.record.probe.vodOnly.empty(), "a group entry with no URI stays live");

    Rig aes;
    aes.fetcher->serve(kBase + "live.m3u8", kMaster);
    aes.fetcher->serve(kBase + "720p60/index.m3u8", media("#EXT-X-KEY:METHOD=AES-128,URI=\"key.bin\"\n"));
    aes.router.load(kBase + "live.m3u8", 0);
    aes.settle();
    check(aes.router.route() == Router::Route::Vod && aes.record.probe.vodOnly == "AES-128 segments", "AES-128 goes to VOD");

    setenv("HLS_ALT_AUDIO", "0", 1);
    Rig off;
    unsetenv("HLS_ALT_AUDIO");
    off.fetcher->serve(kBase + "alt.m3u8", kAltAudioMaster);
    off.fetcher->serve(kBase + "720p60/index.m3u8", kLive);
    off.router.load(kBase + "alt.m3u8", 0);
    off.settle();
    check(off.router.route() == Router::Route::Live, "HLS_ALT_AUDIO=0 routes it the old way");
}

void failure()
{
    printf("a failed fetch\n");
    Rig rig;
    std::string refusal = "[{\"error\":\"Unauthorized\",\"error_code\":\"vod_manifest_restricted\"}]";
    rig.fetcher->serve(kBase + "restricted.m3u8", answer(403, refusal + std::string(5000, ' ')));
    rig.router.load(kBase + "restricted.m3u8", 0);
    auto status = rig.settle();
    check(status.state == State::Error, "Error");
    check(status.error.status == 403 && status.error.message == "HTTP 403", "with the status");
    check(status.error.body.size() == 4096 && !status.error.body.compare(0, refusal.size(), refusal),
        "and the start of the body");
    check(status.error.url == kBase + "restricted.m3u8", "and the URL");
    check(rig.fetcher->asked().size() == 1, "a 4xx isn't tried again");
    check(rig.record.calls.empty() && rig.router.route() == Router::Route::None, "no backend made");

    Rig gone;
    gone.fetcher->serve(kBase + "gone.m3u8", kMaster);
    gone.router.load(kBase + "gone.m3u8", 0);
    status = gone.settle();
    check(status.state == State::Error && status.error.status == 404 && status.error.url == kBase + "720p60/index.m3u8",
        "a media playlist that isn't there names its own URL");

    Rig down;
    down.fetcher->serve(kBase + "down.m3u8", answer(0, "", "Could not resolve host: video.example"));
    down.router.load(kBase + "down.m3u8", 0);
    status = down.settle();
    check(status.state == State::Error && status.error.status == 0
            && status.error.message == "Could not resolve host: video.example",
        "nothing answering gives the fetcher's reason");
    check(down.fetcher->asked().size() == 3, "and gets three tries");

    Rig slow;
    slow.fetcher->serve(kBase + "slow.m3u8", stalled());
    slow.router.load(kBase + "slow.m3u8", 0);
    status = slow.settle();
    check(status.state == State::Error && status.error.status == 0 && status.error.body.empty(),
        "a 200 stalled after its headers fails like no answer");
    check(slow.fetcher->asked().size() == 3, "and gets three tries");
}

void loadDuringProbe()
{
    printf("a load during a probe\n");
    Rig rig;
    rig.fetcher->serve(kBase + "first.m3u8", kMaster);
    rig.fetcher->serve(kBase + "720p60/index.m3u8", kLive);
    rig.fetcher->hold(kBase + "first.m3u8");
    rig.router.load(kBase + "first.m3u8", 0);
    rig.fetcher->waitAsked(kBase + "first.m3u8");
    rig.router.load("https://clips.example/second.mp4", 0);
    auto stopped = rig.fetcher->stopped();
    check(stopped.size() == 1 && stopped[0] == kBase + "first.m3u8", "the first probe's fetch is stopped");
    rig.settle();
    check(rig.router.route() == Router::Route::Vod, "the second load is the one routed");
    check(rig.record.calls.size() >= 1 && rig.record.calls[0] == "vod made" && !rig.called("live made"),
        "nothing made for the first");
    rig.fetcher->release(kBase + "first.m3u8");
}

void passThrough()
{
    printf("calls passed through\n");
    Rig rig;
    rig.fetcher->serve(kBase + "vod.m3u8", kMaster);
    rig.fetcher->serve(kBase + "720p60/index.m3u8", kVod);
    rig.fetcher->hold(kBase + "vod.m3u8");
    rig.router.setVolume(0.5);
    rig.router.setAudioTap(std::make_shared<Media::AudioTap>());
    rig.router.load(kBase + "vod.m3u8", 10);
    rig.router.seek(30);
    rig.router.setQuality(1);
    rig.router.play();
    auto waiting = rig.router.status();
    check(waiting.state == State::Loading && waiting.currentTime == 30 && !waiting.paused && waiting.volume == 0.5,
        "while probing the Router answers with what the page asked");
    rig.fetcher->release(kBase + "vod.m3u8");
    rig.settle();
    check(rig.called("vod load " + kBase + "vod.m3u8 30 probed"), "a seek during the probe moves the start");
    check(rig.index("vod volume 0.5") < rig.index("vod load " + kBase + "vod.m3u8 30 probed")
            && rig.index("vod tapped") < rig.index("vod load " + kBase + "vod.m3u8 30 probed"),
        "the volume and the tap go first");
    check(rig.index("vod quality 1") > rig.index("vod load " + kBase + "vod.m3u8 30 probed")
            && rig.index("vod play") > rig.index("vod quality 1"),
        "then the quality and play");
    rig.router.seek(42);
    check(rig.called("vod seek 42") && rig.router.status().currentTime == 42, "a seek after goes to the backend");
    rig.router.pause();
    rig.router.setMuted(true);
    rig.router.selectTrack(TrackType::Audio, 2);
    check(rig.called("vod pause") && rig.called("vod muted") && rig.called("vod track audio 2"), "and so do the rest");

    rig.router.foregroundReleased();
    check(rig.called("vod released"), "foreground calls go to the backend");
    rig.router.unload();
    check(rig.called("vod unload") && rig.called("vod destroyed"), "unload destroys the backend");
    auto idle = rig.router.status();
    check(idle.state == State::Idle && rig.router.route() == Router::Route::None, "and the Router is idle");
    rig.fetcher->serve(kBase + "720p60/index.m3u8", kLive);
    rig.router.load(kBase + "vod.m3u8", 0);
    rig.settle();
    check(rig.called("live released") && rig.index("live released") > rig.index("live load " + kBase + "vod.m3u8 0 probed"),
        "a backend made in the background hears it");
    check(rig.called("live volume 0.5") && rig.called("live muted") && rig.called("live tapped"),
        "the volume and the tap carry over to the next backend");
    rig.router.setAudioTap(nullptr);
    check(rig.called("live untapped"), "and taking the tap away goes to the backend");
}

// preload=metadata reaches the backend before its load, and play() reads on. A later backend
// starts with whatever was last asked.
void metadataOnly()
{
    printf("metadata only\n");
    Rig rig;
    rig.fetcher->serve(kBase + "vod.m3u8", kMaster);
    rig.fetcher->serve(kBase + "720p60/index.m3u8", kVod);
    rig.router.setMetadataOnly(true);
    rig.router.load(kBase + "vod.m3u8", 0);
    rig.settle();
    check(rig.called("vod metadata only") && rig.index("vod metadata only") < rig.index("vod load " + kBase + "vod.m3u8 0 probed"),
        "metadata only goes to the backend before its load");
    rig.router.play();
    check(rig.called("vod play"), "play() goes to the backend, which reads on");
    rig.router.unload();
    rig.router.load(kBase + "vod.m3u8", 0);
    rig.settle();
    check(rig.called("vod reads on") && rig.index("vod reads on") > rig.index("vod play"), "after play() the next backend reads on");
    rig.router.setMetadataOnly(true);
    check(std::count(rig.record.calls.begin(), rig.record.calls.end(), "vod metadata only") == 2, "a call after the load goes to the backend");
}

void pushedLoad()
{
    printf("a pushed load\n");
    Rig rig;
    rig.router.setVolume(0.5);
    rig.router.setAudioTap(std::make_shared<Media::AudioTap>());
    check(rig.router.loadSamples("blob:pushed") != nullptr && rig.router.route() == Router::Route::Vod,
        "the VOD backend takes pushed samples, with no probe");
    check(rig.index("vod volume 0.5") < rig.index("vod load blob:pushed pushed")
            && rig.index("vod tapped") < rig.index("vod load blob:pushed pushed"),
        "the volume and the tap go first");
}

void logLines()
{
    printf("the log\n");
    Rig rig;
    std::string query = "?token=%7B%22channel%22%7D&sig=0123abcd&p=42";
    rig.fetcher->serve(kBase + "live.m3u8" + query, kMaster);
    rig.fetcher->serve(kBase + "720p60/index.m3u8", kLive);
    rig.fetcher->serve(kBase + "vod.m3u8", kMaster);
    rig.fetcher->serve(kBase + "event.m3u8", kEvent);
    rig.fetcher->serve(kBase + "noavc.m3u8", kNoAvcMaster);
    rig.fetcher->serve(kBase + "1080p60-av1/index.m3u8", kLive);
    rig.fetcher->serve(kBase + "restricted.m3u8", answer(403, "[{\"error\":\"Unauthorized\"}]"));
    rig.fetcher->serve("https://down.example/x.m3u8" + query, answer(0, "", "Could not connect to https://down.example/x.m3u8" + query));

    auto routed = [&](const std::string& url) {
        rig.router.load(url, 0);
        rig.settle();
        return rig.lines.empty() ? std::string() : rig.lines.back();
    };
    check(routed(kBase + "live.m3u8" + query) == "router: /hls/live.m3u8 -> live (live playlist, avc1)", "live, with why");
    rig.fetcher->serve(kBase + "720p60/index.m3u8", kVod);
    check(routed(kBase + "vod.m3u8") == "router: /hls/vod.m3u8 -> vod (ENDLIST)", "a VOD");
    check(routed(kBase + "event.m3u8") == "router: /hls/event.m3u8 -> vod (EVENT playlist)", "an EVENT playlist");
    check(routed(kBase + "noavc.m3u8") == "router: /hls/noavc.m3u8 -> vod (live playlist without avc1)",
        "live with no codec the decoder takes");
    check(routed("https://clips.example/v/clip.mp4" + query) == "router: /v/clip.mp4 -> vod (not HLS)", "a file");
    check(routed(kBase + "restricted.m3u8") == "router: /hls/restricted.m3u8 -> failed (HTTP 403)", "a refusal");
    check(routed("https://down.example/x.m3u8" + query) == "router: /x.m3u8 -> failed (Could not connect to https://down.example/x.m3u8)",
        "nothing answering");
    check(rig.lines.size() == 7, "one line a load");
    bool leaked = false;
    for (auto& line : rig.lines)
        leaked = leaked || line.find("token") != std::string::npos || line.find("sig=") != std::string::npos
            || line.find("0123abcd") != std::string::npos;
    check(!leaked, "no query in any line");
}

void liveVodLive()
{
    printf("live, VOD, live\n");
    Rig rig;
    rig.fetcher->serve(kBase + "live.m3u8", kMaster);
    rig.fetcher->serve(kBase + "720p60/index.m3u8", kLive);
    rig.fetcher->serve(kBase + "vod/master.m3u8", "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=3000000,RESOLUTION=1280x720,"
                                                  "CODECS=\"avc1.4D401F,mp4a.40.2\"\nchunked.m3u8\n");
    rig.fetcher->serve(kBase + "vod/chunked.m3u8", kVod);
    rig.router.play();
    rig.router.load(kBase + "live.m3u8", 0);
    rig.router.play();
    rig.settle();
    check(rig.router.route() == Router::Route::Live && rig.called("live play"), "live plays");
    rig.router.load(kBase + "vod/master.m3u8", 120);
    rig.router.play();
    rig.settle();
    check(rig.router.route() == Router::Route::Vod, "then the VOD goes to the VOD backend");
    check(rig.index("live destroyed") < rig.index("vod made"), "after the live one is gone");
    check(rig.called("vod load " + kBase + "vod/master.m3u8 120 probed") && rig.called("vod play"), "at its start time, playing");
    rig.router.seek(300);
    check(rig.called("vod seek 300"), "a seek reaches it");
    rig.router.load(kBase + "live.m3u8", 0);
    rig.router.play();
    rig.settle();
    check(rig.router.route() == Router::Route::Live, "live again");
    auto& calls = rig.record.calls;
    size_t lastLive = calls.rend() - std::find(calls.rbegin(), calls.rend(), std::string("live made")) - 1;
    check(std::count(calls.begin(), calls.end(), "live made") == 2 && rig.index("vod destroyed") < lastLive,
        "in a new live backend, once the VOD one is gone");
    check(rig.lines.size() == 3 && rig.lines[1] == "router: /hls/vod/master.m3u8 -> vod (ENDLIST)", "a line for each");
}

void screen()
{
    printf("the screen\n");
    Rig rig;
    rig.record.picture = true;
    rig.router.load("https://clips.example/clip.mp4", 0);
    rig.settle();
    Present::VideoFrame frame;
    check(rig.router.videoFrame(frame), "pictures come from the backend");
    std::atomic<bool> quit { false };
    std::thread drawing([&] {
        while (!quit) {
            Present::VideoFrame picture;
            rig.router.videoFrame(picture);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    });
    auto started = std::chrono::steady_clock::now();
    rig.router.unload();
    double waited = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    quit = true;
    drawing.join();
    check(rig.called("vod destroyed") && waited < 0.09, "unload waits for the screen's next call, not the timeout");
    check(!rig.router.videoFrame(frame), "no picture once it's gone");
}

} // namespace

// Each seek counts once in seekGeneration when it lands, the ones before the backend with its
// first picture.
void seekGeneration()
{
    printf("seek generation\n");
    Rig rig;
    rig.fetcher->serve(kBase + "vod.m3u8", kVod);
    rig.fetcher->hold(kBase + "vod.m3u8");
    rig.router.load(kBase + "vod.m3u8", 0);
    rig.router.seek(4);
    check(rig.router.mediaStatus().seekGeneration == 0, "a seek during the probe hasn't landed");
    rig.fetcher->release(kBase + "vod.m3u8");
    rig.settle();
    check(rig.called("vod load " + kBase + "vod.m3u8 4 probed"), "the backend starts where it went");
    check(rig.router.mediaStatus().seekGeneration == 1, "and it lands with the first picture");

    rig.record.holdSeeks = true;
    rig.router.seek(2);
    check(rig.router.mediaStatus().seekGeneration == 1, "a backend's seek waits for it to land");
    rig.record.holdSeeks = false;
    auto first = rig.router.mediaStatus().seekGeneration;
    auto second = rig.router.mediaStatus().seekGeneration;
    check(first == 2 && second == 2, "then counts once");
    rig.router.seek(3);
    rig.router.seek(5);
    check(rig.router.mediaStatus().seekGeneration == 4, "two seeks count twice");

    rig.router.load(kBase + "vod.m3u8", 0);
    rig.settle();
    check(rig.router.mediaStatus().seekGeneration == 0, "a load starts the count over");

    Rig idle;
    idle.router.seek(1);
    check(idle.router.mediaStatus().seekGeneration == 1, "with nothing loaded a seek lands at once");
}

// What the page's window.wiiu.capabilities.player gets, from the factories the Router has.
void features()
{
    printf("features\n");
    Rig rig;
    auto features = rig.router.features();
    check(features.live && features.vod, "live and on-demand, with both backends");
    check(features.seek && features.quality, "seeks and a pick of the variants");
    check(features.ads, "follows stitched ads, with a live backend");
    Router liveOnly(std::make_unique<FakeFetcher>(), [&rig] { return std::make_unique<FakeBackend>("live", rig.record); }, nullptr);
    features = liveOnly.features();
    check(features.live && !features.vod && !features.seek, "live only, with no VOD backend");
    Router vodOnly(std::make_unique<FakeFetcher>(), nullptr, [&rig] { return std::make_unique<FakeBackend>("vod", rig.record); });
    check(!vodOnly.features().ads, "no stitched ads, with no live backend");
}

// What the system is told, on a clock the check moves. The counting stand-in sees each call, so
// a pairing that leaves the console awake after the player is gone shows as starts != ends.
struct Counts {
    int starts { 0 };
    int ends { 0 };
    int restarts { 0 };
    int tv { -1 };
    int drc { -1 };
    int tvCalls { 0 };
    double now { 1000 };
    bool apd { true };
    bool dim { true };
    ScreenWake wake;

    Counts()
        : wake({ [this] { return apd; }, [this] { return dim; }, [this] { ++starts; }, [this] { ++ends; },
              [this](bool on) { tv = on; ++tvCalls; }, [this](bool on) { drc = on; }, [this] { ++restarts; },
              [this] { return now; }, nullptr })
    {
    }

    // The 500 ms the applet's thread sleeps.
    void tick(double ms = ScreenWake::kPollMs)
    {
        now += ms;
        wake.poll();
    }
};

void loadVod(Rig& rig, const std::string& name)
{
    rig.fetcher->serve(kBase + name + ".m3u8", kMaster);
    rig.fetcher->serve(kBase + "720p60/index.m3u8", kVod);
    rig.router.load(kBase + name + ".m3u8", 0);
    rig.settle();
}

void screenWake()
{
    printf("screen wake\n");
    {
        Counts counts;
        Rig rig;
        rig.router.setScreenWake(&counts.wake);
        loadVod(rig, "vod");
        counts.tick();
        check(counts.starts == 0 && counts.tvCalls == 0, "loaded and not playing leaves the timers alone");
        rig.router.play();
        rig.router.status();
        check(counts.starts == 0, "nothing is called before the poll");
        counts.tick();
        check(counts.starts == 1 && counts.wake.awake(), "playing starts video mode on the poll");
        check(counts.tv == 0 && counts.drc == 0 && counts.restarts == 1, "neither screen dims, the timer restarted");
        counts.tick();
        rig.router.status();
        rig.router.mediaStatus();
        counts.tick();
        check(counts.starts == 1 && counts.restarts == 1, "polling again calls nothing");
        rig.router.pause();
        counts.tick(ScreenWake::kFrameMs * 19);
        check(counts.ends == 0 && counts.wake.awake(), "paused 19 frames keeps it");
        counts.tick(ScreenWake::kFrameMs * 2);
        check(counts.ends == 1 && !counts.wake.awake(), "paused 21 frames ends it");
        check(counts.tv == 1 && counts.drc == 1 && counts.restarts == 2, "both screens may dim again, the timer restarted");
        rig.router.play();
        rig.router.status();
        counts.tick();
        check(counts.starts == 2 && counts.tv == 0, "playing again starts it again");
        rig.router.unload();
        check(counts.ends == 2 && !counts.wake.awake() && counts.tv == 1, "unload ends it at once");
    }
    {
        Counts counts;
        Rig rig;
        rig.router.setScreenWake(&counts.wake);
        loadVod(rig, "vod");
        rig.router.play();
        rig.record.buffering = true;
        rig.router.status();
        counts.tick();
        check(counts.starts == 1, "buffering starts it");
        counts.tick();
        counts.tick();
        check(counts.ends == 0, "and keeps it");
        rig.record.buffering = false;
        rig.router.seek(10);
        counts.tick();
        counts.tick();
        check(counts.starts == 1 && counts.ends == 0, "seeking keeps it");
        rig.router.pause();
        counts.tick();
        check(counts.ends == 1, "a pause from there ends it");
    }
    {
        Counts counts;
        Rig rig;
        rig.router.setScreenWake(&counts.wake);
        loadVod(rig, "vod");
        rig.router.play();
        rig.router.status();
        counts.tick();
        rig.record.end = true;
        rig.router.mediaStatus();
        counts.tick();
        check(counts.starts == 1 && counts.ends == 1, "the end of the video ends it");
    }
    {
        Counts counts;
        Rig rig;
        rig.router.setScreenWake(&counts.wake);
        rig.fetcher->serve(kBase + "restricted.m3u8", answer(403, "no"));
        rig.fetcher->hold(kBase + "restricted.m3u8");
        rig.router.load(kBase + "restricted.m3u8", 0);
        rig.router.play();
        counts.tick();
        check(counts.starts == 1, "preparing starts it");
        rig.fetcher->release(kBase + "restricted.m3u8");
        auto status = rig.settle();
        counts.tick();
        check(status.state == State::Error && counts.starts == counts.ends && !counts.wake.awake(),
            "a failure ends it");
    }
    {
        Counts counts;
        Rig first;
        Rig second;
        first.router.setScreenWake(&counts.wake);
        second.router.setScreenWake(&counts.wake);
        loadVod(first, "a");
        loadVod(second, "b");
        first.router.play();
        first.router.status();
        second.router.play();
        second.router.status();
        counts.tick();
        check(counts.starts == 1 && counts.wake.count() == 2, "two playing count as one start");
        first.router.pause();
        counts.tick(ScreenWake::kFrameMs * 30);
        check(counts.ends == 0 && counts.wake.awake(), "one pausing keeps it while the other plays");
        second.router.pause();
        counts.tick(ScreenWake::kFrameMs * 30);
        check(counts.ends == 1, "the last one pausing ends it");
    }
    {
        Counts counts;
        {
            Rig rig;
            rig.router.setScreenWake(&counts.wake);
            loadVod(rig, "vod");
            rig.router.play();
            rig.router.status();
            counts.tick();
            check(counts.wake.awake(), "playing when the Router goes away");
        }
        check(counts.starts == 1 && counts.ends == 1 && !counts.wake.awake(), "destroying it ends it");
    }
    {
        Counts counts;
        Rig rig;
        rig.router.setScreenWake(&counts.wake);
        loadVod(rig, "vod");
        rig.router.play();
        rig.router.status();
        counts.tick();
        rig.router.foregroundReleased();
        check(counts.ends == 0 && counts.starts == 1 && counts.tvCalls == 1, "HOME itself calls nothing");
        counts.tick(ScreenWake::kFrameMs * 21);
        check(counts.ends == 1 && !counts.wake.awake(), "the video it paused ends it on the poll after 20 frames");
        rig.router.status();
        counts.tick();
        check(counts.starts == 1, "a poll under HOME doesn't start it again");
    }
    {
        Counts counts;
        Rig rig;
        rig.router.setScreenWake(&counts.wake);
        loadVod(rig, "vod");
        rig.router.play();
        rig.router.status();
        counts.tick();
        counts.wake.releaseAll();
        check(counts.ends == 1 && !counts.wake.awake(), "releaseAll ends what's left");
        counts.wake.releaseAll();
        check(counts.ends == 1, "and a second one has nothing to end");
    }
    {
        Counts counts;
        counts.apd = false;
        counts.dim = false;
        Rig rig;
        rig.router.setScreenWake(&counts.wake);
        loadVod(rig, "vod");
        rig.router.play();
        rig.router.status();
        counts.tick();
        rig.router.pause();
        counts.tick(ScreenWake::kFrameMs * 30);
        check(counts.starts == 0 && counts.ends == 0 && counts.tvCalls == 0 && counts.restarts == 0,
            "with the system's settings off it calls nothing");
    }
    check(ScreenWake::keepScreenOn(nullptr, nullptr), "MEDIA_KEEP_SCREEN_ON unset is on");
    check(ScreenWake::keepScreenOn("1", nullptr) && ScreenWake::keepScreenOn("", "1"), "anything but 0 is on");
    check(!ScreenWake::keepScreenOn("0", nullptr), "MEDIA_KEEP_SCREEN_ON=0 turns it off");
    check(!ScreenWake::keepScreenOn(nullptr, "0") && !ScreenWake::keepScreenOn("1", "0"), "so does PLAYER_KEEP_AWAKE=0");
}

void home()
{
    printf("HOME\n");
    {
        Counts counts;
        Rig rig;
        rig.router.setScreenWake(&counts.wake);
        loadVod(rig, "vod");
        rig.router.seek(42);
        rig.router.play();
        rig.router.status();
        counts.tick();
        rig.router.foregroundReleased();
        check(!rig.called("vod pause"), "the release itself leaves the backend to stop its own decoding");
        rig.router.foregroundAcquired();
        check(rig.called("vod pause") && !rig.called("vod seek 0"), "coming back pauses it without a seek");
        auto status = rig.router.status();
        check(status.paused && status.currentTime == 42, "the page sees it paused where it was");
        check(!rig.lines.empty() && rig.lines.back() == "router: back from HOME, paused at 42.0 s", "the log says where");
        counts.tick(ScreenWake::kFrameMs * 30);
        rig.router.status();
        counts.tick(ScreenWake::kFrameMs * 30);
        check(counts.starts == 1 && counts.ends == 1 && !counts.wake.awake(), "and it never starts again by itself");
        rig.router.play();
        status = rig.router.status();
        check(!status.paused, "a press on play plays it");
    }
    {
        Rig rig;
        rig.router.setHomePause(false);
        loadVod(rig, "vod");
        rig.router.play();
        rig.router.foregroundReleased();
        rig.router.foregroundAcquired();
        check(!rig.called("vod pause") && !rig.called("vod seek 0"), "PLAYER_HOME_PAUSE=0 leaves it playing");
    }
    {
        Rig rig;
        rig.fetcher->serve(kBase + "live.m3u8", kMaster);
        rig.fetcher->serve(kBase + "720p60/index.m3u8", kLive);
        rig.router.load(kBase + "live.m3u8", 0);
        rig.settle();
        check(rig.router.route() == Router::Route::Live, "a live load goes the live way");
        rig.router.play();
        rig.router.foregroundReleased();
        rig.router.foregroundAcquired();
        check(!rig.called("live pause") && !rig.called("live seek 0"), "a live load stays as it was");
    }
    {
        Rig rig;
        rig.router.setHomeRewind(true);
        loadVod(rig, "vod");
        rig.router.seek(42);
        rig.router.play();
        rig.router.foregroundReleased();
        rig.router.foregroundAcquired();
        auto status = rig.router.status();
        check(status.paused && status.currentTime == 0 && rig.called("vod seek 0"), "PLAYER_HOME_REWIND=1 goes back to 0:00");
        rig.router.foregroundReleased();
        rig.router.foregroundAcquired();
        check(std::count(rig.record.calls.begin(), rig.record.calls.end(), "vod seek 0") == 2, "each trip back rewinds it once");
    }
    {
        Rig rig;
        loadVod(rig, "vod");
        rig.router.seek(42);
        rig.router.foregroundReleased();
        rig.router.foregroundAcquired();
        rig.router.foregroundReleased();
        rig.router.foregroundAcquired();
        check(std::count(rig.record.calls.begin(), rig.record.calls.end(), "vod pause") == 2, "each trip back pauses it once");
        check(rig.router.status().currentTime == 42, "and the position stays");
    }
}

// A seek to NaN, which an app's own call can send, reads as the start.
void seekNotANumber()
{
    printf("seek to NaN\n");
    Rig rig;
    rig.fetcher->serve(kBase + "vod.m3u8", kVod);
    rig.fetcher->hold(kBase + "vod.m3u8");
    rig.router.load(kBase + "vod.m3u8", 0);
    rig.router.seek(std::nan(""));
    rig.fetcher->release(kBase + "vod.m3u8");
    rig.settle();
    check(rig.called("vod load " + kBase + "vod.m3u8 0 probed"), "the backend starts at 0, not at NaN");
}

int main()
{
    features();
    live();
    redirected();
    liveWithoutLiveBackend();
    vod();
    event();
    eventThatEnds();
    neverLive();
    file();
    mixedMaster();
    vodOnlyLive();
    failure();
    loadDuringProbe();
    passThrough();
    metadataOnly();
    pushedLoad();
    logLines();
    liveVodLive();
    screen();
    seekGeneration();
    seekNotANumber();
    screenWake();
    home();
    if (failures) {
        printf("%d failed\n", failures);
        return 1;
    }
    printf("all passed\n");
    return 0;
}
