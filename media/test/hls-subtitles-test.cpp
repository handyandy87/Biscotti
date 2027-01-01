// Checks HlsSubtitles following a WebVTT rendition from a fake fetcher: a VOD playlist read around
// the position, cues timed by X-TIMESTAMP-MAP onto the player's timeline, a segment with no map
// timed by the playlist, a failed segment left out, and a live playlist with no map dropped.
//
//   hls-subtitles-test

#include "HlsSubtitles.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>
#include <thread>

using namespace Media;

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        ++failures;
}

bool near(double a, double b)
{
    return std::fabs(a - b) < 0.01;
}

class FakeFetcher : public Fetcher {
public:
    explicit FakeFetcher(std::map<std::string, std::string> answers)
        : m_answers(std::move(answers))
    {
    }

    static constexpr int kStalled = -1;

    // url answers status its first count times. kStalled is a 200 that stalled after its headers,
    // the way CurlFetcher answers one: not complete, an error and no body.
    void failFirst(const std::string& url, int count, int status = 503)
    {
        m_failing[url] = count;
        m_failStatus[url] = status;
    }
    // How many times url was asked for.
    int asked(const std::string& url)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_asked[url];
    }

    Response get(const std::string& url, const std::atomic<bool>&) override
    {
        {
            std::lock_guard<std::mutex> locker(m_lock);
            ++m_asked[url];
        }
        Response response;
        auto failing = m_failing.find(url);
        if (failing != m_failing.end() && failing->second > 0) {
            --failing->second;
            response.status = m_failStatus[url];
            if (response.status == kStalled) {
                response.status = 200;
                response.complete = false;
                response.error = "Operation too slow. Less than 1 bytes/sec transferred the last 5 seconds";
            }
            return response;
        }
        auto found = m_answers.find(url);
        if (found == m_answers.end()) {
            response.status = 404;
            return response;
        }
        response.status = 200;
        response.body.assign(found->second.begin(), found->second.end());
        return response;
    }

private:
    std::map<std::string, std::string> m_answers;
    std::map<std::string, int> m_failing;
    std::map<std::string, int> m_failStatus;
    std::mutex m_lock;
    std::map<std::string, int> m_asked;
};

struct Collected {
    std::mutex lock;
    std::vector<TextCue> cues;
    std::vector<std::string> lines;
};

// Runs a follower until wanted cues came or eight seconds pass.
void follow(const std::map<std::string, std::string>& answers, HlsSubtitles::Where where, Collected& out, size_t wanted,
    std::unique_ptr<FakeFetcher> fetcher = nullptr)
{
    if (!fetcher)
        fetcher = std::make_unique<FakeFetcher>(answers);
    HlsSubtitles subtitles(std::move(fetcher), 3, "http://host/subs.m3u8", [where] { return where; },
        [&out](std::vector<TextCue>&& cues) {
            std::lock_guard<std::mutex> locker(out.lock);
            for (auto& cue : cues)
                out.cues.push_back(std::move(cue));
        },
        [&out](const std::string& line) {
            std::lock_guard<std::mutex> locker(out.lock);
            out.lines.push_back(line);
        });
    for (int tick = 0; tick < 800; ++tick) {
        {
            std::lock_guard<std::mutex> locker(out.lock);
            if (out.cues.size() >= wanted)
                break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    // A little longer, so a segment that shouldn't be read would have been.
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
}

bool logged(Collected& out, const char* part)
{
    std::lock_guard<std::mutex> locker(out.lock);
    for (auto& line : out.lines) {
        if (line.find(part) != std::string::npos)
            return true;
    }
    return false;
}

const std::string kVod = "#EXTM3U\n#EXT-X-TARGETDURATION:10\n#EXT-X-PLAYLIST-TYPE:VOD\n"
                         "#EXTINF:10,\nseg0.vtt\n#EXTINF:10,\nseg1.vtt\n#EXTINF:10,\nseg2.vtt\n"
                         "#EXTINF:10,\nseg3.vtt\n#EXTINF:10,\nseg4.vtt\n#EXTINF:10,\nseg5.vtt\n#EXT-X-ENDLIST\n";

std::string segment(const char* map, const char* times, const char* text)
{
    std::string body = "WEBVTT\n";
    if (map)
        body += std::string("X-TIMESTAMP-MAP=") + map + "\n";
    return body + "\n" + times + "\n" + text + "\n";
}

void fetchLimits()
{
    struct Requests {
        Limits playlist;
        Limits whole;
        Limits range;
    } requests;
    struct Limited : FakeFetcher {
        Limited(const std::map<std::string, std::string>& answers, Requests& requests)
            : FakeFetcher(answers)
            , seen(requests)
        {
        }

        Response getLimited(const std::string& url, const Limits& limits, const std::atomic<bool>& stop) override
        {
            if (Hls::isHlsUrl(url))
                seen.playlist = limits;
            else
                seen.whole = limits;
            return get(url, stop);
        }
        Response getRangeLimited(const std::string& url, uint64_t offset, uint64_t length, const Limits& limits,
            const std::atomic<bool>& stop) override
        {
            seen.range = limits;
            return getRange(url, offset, length, stop);
        }
        Requests& seen;
    };
    auto body = segment(nullptr, "00:00:00.000 --> 00:00:01.000", "text");
    std::map<std::string, std::string> answers {
        { "http://host/subs.m3u8", "#EXTM3U\n#EXTINF:1,\na.vtt\n#EXTINF:1,\n#EXT-X-BYTERANGE:" + std::to_string(body.size())
            + "@0\nb.vtt\n#EXT-X-ENDLIST\n" },
        { "http://host/a.vtt", body },
        { "http://host/b.vtt", body },
    };
    Collected out;
    follow(answers, { true }, out, 2, std::make_unique<Limited>(answers, requests));
    auto same = [](Limits a, Limits b) { return a.maxBody == b.maxBody && a.totalSeconds == b.totalSeconds; };
    check(same(requests.playlist, Hls::kPlaylistLimits), "subtitle playlists use the playlist size and time limits");
    check(same(requests.whole, Hls::kSegmentLimits), "whole subtitles use the segment size and time limits");
    check(same(requests.range, Hls::kSegmentLimits), "ranged subtitles use the segment size and time limits");
}

void vodWithMap()
{
    // The media's clock starts at 10 s (MPEGTS 900000) and the player's at 0.
    std::map<std::string, std::string> answers {
        { "http://host/subs.m3u8", kVod },
        { "http://host/seg0.vtt", segment("MPEGTS:900000,LOCAL:00:00:00.000", "00:00:01.000 --> 00:00:03.000", "zero") },
        { "http://host/seg1.vtt", segment("MPEGTS:900000,LOCAL:00:00:00.000", "00:00:11.000 --> 00:00:13.500", "one") },
        { "http://host/seg2.vtt", segment(nullptr, "00:00:21.000 --> 00:00:22.000", "two") },
        { "http://host/seg5.vtt", segment("MPEGTS:900000,LOCAL:00:00:00.000", "00:00:51.000 --> 00:00:52.000", "five") },
    };
    HlsSubtitles::Where where;
    where.known = true;
    where.position = 12;
    where.mediaToPlayer = -10;
    Collected out;
    follow(answers, where, out, 3);
    bool zero = false, one = false, two = false, five = false;
    for (auto& cue : out.cues) {
        check(cue.track == 3, "a cue carries its track");
        if (cue.block.find("zero") != std::string::npos)
            zero = near(cue.start, 1) && near(cue.end, 3);
        if (cue.block.find("one") != std::string::npos)
            one = near(cue.start, 11) && near(cue.end, 13.5) && cue.block.find("00:00:11.000 --> 00:00:13.500") != std::string::npos;
        if (cue.block.find("two") != std::string::npos)
            two = near(cue.start, 21);
        if (cue.block.find("five") != std::string::npos)
            five = true;
    }
    check(zero, "a segment behind the position is read, timed by its map");
    check(one, "the segment at the position is timed by its map, block and all");
    check(two, "a segment with no map goes by the playlist's times");
    check(!five, "a segment past kAhead isn't read");
    check(logged(out, "track 3, 6 segments"), "the playlist's line is logged");
    check(logged(out, "track 3's first segment, 1 cues"), "the first segment's line is logged");
    check(logged(out, "segment 3 failed (404), left out") || logged(out, "segment 4 failed (404), left out"),
        "a missing segment is left out and logged");
}

// A segment that fails all its tries with a 5xx, a 429 or a stall after its 200 headers is asked
// for again later, not left out for good.
void failedThenBack(int status, const char* line, const char* what)
{
    std::map<std::string, std::string> answers {
        { "http://host/subs.m3u8", "#EXTM3U\n#EXT-X-TARGETDURATION:10\n#EXT-X-PLAYLIST-TYPE:VOD\n"
                                   "#EXTINF:10,\nseg0.vtt\n#EXTINF:10,\nseg1.vtt\n#EXT-X-ENDLIST\n" },
        { "http://host/seg0.vtt", segment(nullptr, "00:00:01.000 --> 00:00:02.000", "zero") },
        { "http://host/seg1.vtt", segment(nullptr, "00:00:11.000 --> 00:00:12.000", "one") },
    };
    auto fetcher = std::make_unique<FakeFetcher>(answers);
    fetcher->failFirst("http://host/seg1.vtt", 3, status);
    HlsSubtitles::Where where;
    where.known = true;
    where.position = 11;
    Collected out;
    follow(answers, where, out, 2, std::move(fetcher));
    bool one = false;
    for (auto& cue : out.cues)
        one = one || cue.block.find("one") != std::string::npos;
    check(logged(out, line), what);
    check(one, "and read once it answers");
}

// A VOD segment that never answers is put off a few times, then left out.
void failedForGood()
{
    std::map<std::string, std::string> answers {
        { "http://host/subs.m3u8", "#EXTM3U\n#EXT-X-TARGETDURATION:10\n#EXT-X-PLAYLIST-TYPE:VOD\n"
                                   "#EXTINF:10,\nseg0.vtt\n#EXT-X-ENDLIST\n" },
    };
    auto fetcher = std::make_unique<FakeFetcher>(answers);
    fetcher->failFirst("http://host/seg0.vtt", 1000);
    FakeFetcher* seen = fetcher.get();
    HlsSubtitles::Where where;
    where.known = true;
    where.position = 1;
    Collected out;
    {
        HlsSubtitles subtitles(std::move(fetcher), 3, "http://host/subs.m3u8", [where] { return where; },
            [](std::vector<TextCue>&&) { },
            [&out](const std::string& line) {
                std::lock_guard<std::mutex> locker(out.lock);
                out.lines.push_back(line);
            });
        for (int tick = 0; tick < 2500 && !logged(out, "left out"); ++tick)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        check(logged(out, "segment 0 failed (503), left out"), "a 503 segment is left out after its rounds");
        int asked = seen->asked("http://host/seg0.vtt");
        std::this_thread::sleep_for(std::chrono::milliseconds(1500));
        check(asked == 9 && seen->asked("http://host/seg0.vtt") == asked, "three rounds of three tries, then never again");
    }
}

void liveWithoutMap()
{
    std::map<std::string, std::string> answers {
        { "http://host/subs.m3u8", "#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXT-X-MEDIA-SEQUENCE:40\n"
                                   "#EXTINF:2,\nl40.vtt\n#EXTINF:2,\nl41.vtt\n#EXTINF:2,\nl42.vtt\n#EXTINF:2,\nl43.vtt\n" },
        { "http://host/l41.vtt", segment(nullptr, "00:00:01.000 --> 00:00:02.000", "live") },
        { "http://host/l42.vtt", segment(nullptr, "00:00:03.000 --> 00:00:04.000", "live") },
        { "http://host/l43.vtt", segment(nullptr, "00:00:05.000 --> 00:00:06.000", "live") },
    };
    HlsSubtitles::Where where;
    where.known = true;
    where.live = true;
    Collected out;
    follow(answers, where, out, 1);
    check(out.cues.empty(), "live cues with no map are dropped");
    check(logged(out, "is live with no X-TIMESTAMP-MAP"), "and that's logged");
    check(!logged(out, "segment 40"), "live starts three segments from the end");
}

void noPlaylist()
{
    HlsSubtitles::Where where;
    where.known = true;
    Collected out;
    {
        HlsSubtitles subtitles(std::make_unique<FakeFetcher>(std::map<std::string, std::string> {}), 1, "http://host/none.m3u8",
            [where] { return where; }, [](std::vector<TextCue>&&) {},
            [&out](const std::string& line) {
                std::lock_guard<std::mutex> locker(out.lock);
                out.lines.push_back(line);
            });
        // Gone before its retries finish, so stopping during a wait is checked too.
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    check(logged(out, "track 1's playlist failed (404)"), "a playlist that won't load is logged");
}

} // namespace

int main()
{
    fetchLimits();
    vodWithMap();
    failedThenBack(503, "segment 1 failed (503), asked for again later", "a 503 segment is put off");
    failedThenBack(429, "segment 1 failed (429), asked for again later", "a 429 segment is put off");
    failedThenBack(FakeFetcher::kStalled, "segment 1 failed (0), asked for again later",
        "a segment stalled after its 200 headers is put off");
    failedForGood();
    liveWithoutMap();
    noPlaylist();
    if (failures) {
        printf("%d failed\n", failures);
        return 1;
    }
    printf("all passed\n");
    return 0;
}
