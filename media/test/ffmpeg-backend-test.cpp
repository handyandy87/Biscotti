// Checks FfmpegBackend on stand-ins: a fetcher that answers from captured playlists and a captured
// VOD segment, a range fetcher over a progressive MP4, and media/test/fakes for the decoder, AX and
// the clock. Playing runs in real time, so each check plays only a few seconds.
//
//   ffmpeg-backend-test <playlists> <init.mp4> <segment.mp4> <progressive.mp4> [clip.mp4...]
//   ffmpeg-backend-test --audio <codec> <file> [<codec> <file>...]
//
// playlists is the folder with vod-master.txt and vod-media-{360p,480p,720p}.txt, each with its
// request above its #EXTM3U. The segment stands in for every segment of the VOD, moved in time to
// where each one plays, and its five 2 s pieces make up an EVENT playlist that grows and then ends.
// HlsStream, which follows those playlists for FfmpegBackend, also gets checked on its own against
// a fake server: where a VOD and an EVENT playlist start, how they grow and where they end.
// --audio plays each sound file alone instead, checking its codec is the one given (aac, mp3, ac3
// eac3, opus, flac or vorbis, the last three with PLAYER_AUDIO_FORMATS=1) and its sound reaches the voices.

#include "FakeAudio.h"
#include "FakeAx.h"
#include "PlayerTuning.h"
#include "FakeDecoder.h"
#include "AudioHandoff.h"
#include "FfmpegBackend.h"
#include "Hls.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;
using State = Biscotti::Player::State;

constexpr double kClose = 0.1;
const char kForbidden[] = "[{\"type\":\"error\",\"error\":\"Unauthorized\",\"error_code\":\"unauthorized_entitlements\"}]";

int failures = 0;

void check(bool ok, const char* what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        ++failures;
    }
}

const char* stateName(State state)
{
    switch (state) {
    case State::Idle:
        return "idle";
    case State::Loading:
        return "loading";
    case State::Ready:
        return "ready";
    case State::Playing:
        return "playing";
    case State::Paused:
        return "paused";
    case State::Buffering:
        return "buffering";
    case State::Ended:
        return "ended";
    case State::Error:
        return "error";
    }
    return "?";
}

std::vector<uint8_t> readFile(const std::string& path)
{
    std::ifstream file(path, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

// A captured playlist: the URL from its request line and the body from #EXTM3U on.
struct Captured {
    std::string url;
    std::string body;
};

Captured readCaptured(const std::string& path)
{
    auto bytes = readFile(path);
    std::string text(bytes.begin(), bytes.end());
    Captured captured;
    size_t get = text.find("GET ");
    if (get != std::string::npos)
        captured.url = text.substr(get + 4, text.find('\n', get) - get - 4);
    size_t body = text.find("#EXTM3U");
    if (body != std::string::npos)
        captured.body = text.substr(body);
    return captured;
}

uint32_t read32(const uint8_t* at)
{
    return (uint32_t(at[0]) << 24) | (uint32_t(at[1]) << 16) | (uint32_t(at[2]) << 8) | at[3];
}

void write32(uint8_t* at, uint32_t value)
{
    at[0] = value >> 24;
    at[1] = value >> 16;
    at[2] = value >> 8;
    at[3] = value;
}

// Calls each box in [begin, end) with its type, where its body starts and where it ends.
void boxes(const uint8_t* data, size_t begin, size_t end, const std::function<void(const char*, size_t, size_t)>& each)
{
    while (begin + 8 <= end) {
        uint64_t size = read32(data + begin);
        size_t header = 8;
        if (size == 1) {
            size = (uint64_t(read32(data + begin + 8)) << 32) | read32(data + begin + 12);
            header = 16;
        } else if (!size)
            size = end - begin;
        if (size < header || begin + size > end)
            return;
        char type[5] = { };
        memcpy(type, data + begin + 4, 4);
        each(type, begin + header, begin + size);
        begin += size;
    }
}

// Each track's timescale, by track id, from an init segment's moov.
std::map<uint32_t, uint32_t> timescales(const std::vector<uint8_t>& init)
{
    std::map<uint32_t, uint32_t> found;
    const uint8_t* data = init.data();
    boxes(data, 0, init.size(), [&](const char* type, size_t body, size_t end) {
        if (strcmp(type, "moov"))
            return;
        boxes(data, body, end, [&](const char* type, size_t body, size_t end) {
            if (strcmp(type, "trak"))
                return;
            uint32_t track = 0;
            uint32_t timescale = 0;
            boxes(data, body, end, [&](const char* type, size_t body, size_t end) {
                if (!strcmp(type, "tkhd"))
                    track = read32(data + body + (data[body] ? 20 : 12));
                if (strcmp(type, "mdia"))
                    return;
                boxes(data, body, end, [&](const char* type, size_t body, size_t) {
                    if (!strcmp(type, "mdhd"))
                        timescale = read32(data + body + (data[body] ? 20 : 12));
                });
            });
            found[track] = timescale;
        });
    });
    return found;
}

// segment with each track's tfdt moved by seconds. The captured tfdts are 32 bits, which
// run out at about 4295 s of the video's microseconds, so false when a time would go past that.
bool shift(std::vector<uint8_t>& segment, double seconds, const std::map<uint32_t, uint32_t>& timescales)
{
    bool ok = true;
    uint8_t* data = segment.data();
    boxes(data, 0, segment.size(), [&](const char* type, size_t body, size_t end) {
        if (strcmp(type, "moof"))
            return;
        boxes(data, body, end, [&](const char* type, size_t body, size_t end) {
            if (strcmp(type, "traf"))
                return;
            uint32_t track = 0;
            boxes(data, body, end, [&](const char* type, size_t body, size_t) {
                if (!strcmp(type, "tfhd"))
                    track = read32(data + body + 4);
                if (strcmp(type, "tfdt"))
                    return;
                auto timescale = timescales.find(track);
                if (timescale == timescales.end() || data[body]) {
                    ok = false;
                    return;
                }
                int64_t time = int64_t(read32(data + body + 4)) + std::llround(seconds * timescale->second);
                if (time < 0 || time > int64_t(UINT32_MAX)) {
                    ok = false;
                    return;
                }
                write32(data + body + 4, static_cast<uint32_t>(time));
            });
        });
    });
    return ok;
}

// The segment cut where each emsg starts, which on Twitch is every 2 s at a keyframe.
std::vector<std::vector<uint8_t>> pieces(const std::vector<uint8_t>& segment)
{
    std::vector<size_t> starts;
    boxes(segment.data(), 0, segment.size(), [&](const char* type, size_t body, size_t) {
        if (!strcmp(type, "emsg"))
            starts.push_back(body - 8);
    });
    starts.push_back(segment.size());
    std::vector<std::vector<uint8_t>> cut;
    for (size_t index = 0; index + 1 < starts.size(); ++index)
        cut.emplace_back(segment.begin() + starts[index], segment.begin() + starts[index + 1]);
    return cut;
}

// The name at the end of a URL's path.
std::string lastName(const std::string& url)
{
    std::string path = url.substr(0, url.find_first_of("?#"));
    return path.substr(path.rfind('/') + 1);
}

class FakeFetcher final : public Media::Fetcher {
public:
    // Answers url before anything else when it gives a status.
    std::function<Media::Response(const std::string& url)> special;
    std::map<std::string, std::string> playlists;
    std::vector<uint8_t> init;
    std::vector<uint8_t> segment;
    std::map<uint32_t, uint32_t> scales;
    // What segment seg10 is: VOD segment N plays it moved by (N - kSource) * 10 s.
    static constexpr int kSource = 10;
    // Segment holdSegment's answer waits until the fetch is stopped, while holding says so, and
    // stopped counts the answers that never came.
    std::atomic<int> holdSegment { -1 };
    std::atomic<bool> holding { false };
    std::atomic<unsigned> stopped { 0 };

    Media::Response get(const std::string& url, const std::atomic<bool>& stop) override
    {
        {
            std::lock_guard<std::mutex> locker(m_lock);
            m_requests.push_back(url);
        }
        int held = -1;
        if (holdSegment >= 0 && sscanf(lastName(url).c_str(), "%d", &held) == 1 && held == holdSegment) {
            holding = true;
            while (!stop)
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            holding = false;
            ++stopped;
            return { };
        }
        Media::Response response;
        if (special) {
            response = special(url);
            if (response.status)
                return response;
        }
        auto playlist = playlists.find(url);
        if (playlist != playlists.end()) {
            response.status = 200;
            response.body.assign(playlist->second.begin(), playlist->second.end());
            return response;
        }
        std::string name = lastName(url);
        if (name == "init-0.mp4") {
            response.status = 200;
            response.body = init;
            return response;
        }
        int number = -1;
        if (sscanf(name.c_str(), "%d", &number) == 1 && number >= 0) {
            // The times would pass 32 bits late in the VOD, so they wrap every 100 segments, a
            // jump the backend moves back in line.
            response.body = segment;
            if (!shift(response.body, ((number % 100) - kSource) * 10.0, scales)) {
                response.status = 500;
                response.body.clear();
                return response;
            }
            response.status = 200;
            return response;
        }
        response.status = 404;
        return response;
    }

    unsigned count(const std::string& part)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return static_cast<unsigned>(std::count_if(
            m_requests.begin(), m_requests.end(), [&](const std::string& url) { return url.find(part) != std::string::npos; }));
    }

private:
    std::mutex m_lock;
    std::vector<std::string> m_requests;
};

// Serves a file's bytes the way a server that honors Range does, except that answer number
// shortAnswer comes back with half of what it was asked for. Once holdIn more bytes have gone out,
// the next answer takes 2 s, for a seek to land in, and a stop in that time ends it the way curl's
// ends when stopped. A request for stuckUrl gets nothing until it's stopped.
class FakeRangeFetcher final : public Media::RangeFetcher {
public:
    std::vector<uint8_t> file;
    std::string url;
    std::string stuckUrl;
    // The first answer holds the whole of a small file, so it's the one cut short.
    unsigned shortAnswer { 1 };
    std::atomic<unsigned> answers { 0 };
    std::atomic<unsigned> shortened { 0 };
    // Most bytes in one answer, as from a server that sends less than asked, so a small file still
    // takes a request every few blocks read. 0 for no limit.
    size_t most { 0 };
    // -1 for no hold.
    std::atomic<int64_t> holdIn { -1 };
    std::atomic<bool> holding { false };
    std::atomic<unsigned> stopped { 0 };
    std::atomic<bool> stuckWaiting { false };

    Media::RangeResponse getRange(const std::string& wanted, int64_t offset, size_t length, const std::atomic<bool>& stop) override
    {
        auto stoppedResponse = [this] {
            ++stopped;
            Media::RangeResponse response;
            response.status = 206;
            response.error = "Callback aborted";
            return response;
        };
        if (stop)
            return stoppedResponse();
        if (wanted == url && holdIn == 0) {
            holdIn = -1;
            holding = true;
            auto until = Clock::now() + std::chrono::seconds(2);
            while (!stop && Clock::now() < until)
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            holding = false;
            if (stop)
                return stoppedResponse();
        }
        Media::RangeResponse response;
        if (!stuckUrl.empty() && wanted == stuckUrl) {
            stuckWaiting = true;
            while (!stop)
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            stuckWaiting = false;
            response.error = "stopped";
            return response;
        }
        if (wanted != url) {
            response.status = 404;
            const char body[] = "<html>not here</html>";
            response.body.assign(body, body + strlen(body));
            return response;
        }
        unsigned number = ++answers;
        if (offset >= static_cast<int64_t>(file.size())) {
            response.status = 416;
            return response;
        }
        size_t take = std::min(length, file.size() - static_cast<size_t>(offset));
        if (most)
            take = std::min(take, most);
        if (number == shortAnswer && take > 1) {
            take /= 2;
            ++shortened;
        }
        response.status = 206;
        response.fileSize = static_cast<int64_t>(file.size());
        response.body.assign(file.begin() + offset, file.begin() + offset + static_cast<int64_t>(take));
        if (holdIn > 0)
            holdIn = std::max<int64_t>(holdIn - static_cast<int64_t>(take), 0);
        return response;
    }
};

// The screen's thread, asking for a picture every 16 ms the way the compositor does.
class Screen {
public:
    explicit Screen(Media::FfmpegBackend& backend)
        : m_backend(backend)
        , m_thread([this] { run(); })
    {
    }

    ~Screen()
    {
        m_stop = true;
        m_thread.join();
    }

    void setBackground(bool background) { m_background = background; }
    unsigned pictures() const { return m_pictures; }
    unsigned overwritten() const { return m_overwritten; }

private:
    void run()
    {
        int shown = -1;
        unsigned generation = 0;
        while (!m_stop) {
            if (shown >= 0 && FakeDecoder::generation(shown) != generation) {
                ++m_overwritten;
                printf("FAIL: texture %d got decoded into while on screen\n", shown);
                shown = -1;
            }
            Present::VideoFrame frame;
            if (!m_background && m_backend.videoFrame(frame)) {
                int texture = FakeDecoder::index(frame.luma);
                unsigned now = FakeDecoder::generation(texture);
                if (texture != shown || now != generation)
                    ++m_pictures;
                shown = texture;
                generation = now;
            } else
                shown = -1;
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
    }

    Media::FfmpegBackend& m_backend;
    std::atomic<bool> m_stop { false };
    std::atomic<bool> m_background { false };
    std::atomic<unsigned> m_pictures { 0 };
    std::atomic<unsigned> m_overwritten { 0 };
    std::thread m_thread;
};

bool waitFor(const std::function<bool()>& done, double seconds)
{
    auto deadline = Clock::now() + std::chrono::duration<double>(seconds);
    while (Clock::now() < deadline) {
        if (done())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return done();
}

void sleepFor(double seconds)
{
    std::this_thread::sleep_for(std::chrono::duration<double>(seconds));
}

// Waits for Playing and returns how far the position is from target then, or a large number.
double landing(Media::FfmpegBackend& backend, double target, double seconds = 10)
{
    Biscotti::Player::Status status;
    bool playing = waitFor(
        [&] {
            status = backend.status();
            return status.state == State::Playing || status.state == State::Error;
        },
        seconds);
    if (!playing || status.state != State::Playing) {
        printf("  never played at %.2f: %s %s\n", target, stateName(status.state), status.error.message.c_str());
        return 1e9;
    }
    return std::fabs(status.currentTime - target);
}

// Held while quietOptions()'s log appends to its lines, and while a check reads them.
std::mutex logLock;

Media::FfmpegBackend::Options quietOptions(std::vector<std::string>* lines = nullptr)
{
    Media::FfmpegBackend::Options options;
    options.log = [lines](const std::string& line) {
        std::lock_guard<std::mutex> locker(logLock);
        if (lines)
            lines->push_back(line);
        if (getenv("VOD_TEST_LOG"))
            printf("    backend: %s\n", line.c_str());
    };
    return options;
}

// The lines logged so far that have text in them, read while the backend may still log.
std::vector<std::string> loggedWith(const std::vector<std::string>& lines, const char* text)
{
    std::lock_guard<std::mutex> locker(logLock);
    std::vector<std::string> found;
    for (auto& line : lines) {
        if (line.find(text) != std::string::npos)
            found.push_back(line);
    }
    return found;
}

struct Fixture {
    Captured master;
    std::vector<Captured> media;
    std::vector<uint8_t> init;
    std::vector<uint8_t> segment;
    std::vector<uint8_t> progressive;
    double duration { 0 };
};

std::unique_ptr<FakeFetcher> vodFetcher(const Fixture& fixture)
{
    auto fetcher = std::make_unique<FakeFetcher>();
    fetcher->playlists[fixture.master.url] = fixture.master.body;
    // Every variant gets the 360p playlist's segments, which all run the same length on Twitch.
    std::istringstream lines(fixture.master.body);
    for (std::string line; std::getline(lines, line);) {
        if (!line.empty() && line[0] != '#')
            fetcher->playlists[line] = fixture.media[0].body;
    }
    for (auto& media : fixture.media)
        fetcher->playlists[media.url] = media.body;
    fetcher->init = fixture.init;
    fetcher->segment = fixture.segment;
    fetcher->scales = timescales(fixture.init);
    return fetcher;
}

// A master with two variants over a finished VOD of ten 1 s segments, or over an EVENT playlist
// that starts with six, gains one every half second and ends at twelve. Segment bodies say which
// variant and sequence they are.
class PlaylistServer final : public Media::Fetcher {
public:
    explicit PlaylistServer(bool event)
        : m_event(event)
        , m_start(Clock::now())
    {
    }

    Media::Response get(const std::string& url, const std::atomic<bool>&) override
    {
        std::lock_guard<std::mutex> locker(m_lock);
        Media::Response response;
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
            body = "#EXTM3U\n" + (m_masters++ % 2 ? low + high : high + low);
        } else if (url.find("/media.m3u8") != std::string::npos) {
            char variant = url[url.size() - 12];
            body = "#EXTM3U\n#EXT-X-TARGETDURATION:6\n";
            uint64_t count = 10;
            if (m_event) {
                double seconds = std::chrono::duration<double>(Clock::now() - m_start).count();
                count = std::min<uint64_t>(12, 6 + static_cast<uint64_t>(seconds / 0.5));
                body += "#EXT-X-PLAYLIST-TYPE:EVENT\n";
            }
            body += "#EXT-X-MEDIA-SEQUENCE:0\n";
            body += std::string("#EXT-X-MAP:URI=\"init-") + variant + ".mp4\"\n";
            for (uint64_t sequence = 0; sequence < count; ++sequence)
                body += "#EXTINF:1.000,\nseg-" + std::to_string(sequence) + ".mp4\n";
            if (!m_event || count == 12)
                body += "#EXT-X-ENDLIST\n";
        } else
            body = url.substr(url.rfind('/') - 1);
        response.body.assign(body.begin(), body.end());
        return response;
    }

private:
    bool m_event;
    Clock::time_point m_start;
    std::mutex m_lock;
    unsigned m_masters { 0 };
};

// Takes the chunks HlsStream hands, and never has anything ahead, so it fetches as fast as it goes.
class PlaylistCollector final : public Media::HlsStream::Client {
public:
    struct Got {
        bool init;
        std::string body;
        uint64_t sequence;
        double start;
    };

    void variants(const std::vector<Media::Hls::Variant>& list) override
    {
        names.clear();
        for (auto& variant : list)
            names += variant.name + " ";
    }
    void playlist(bool isLive, double length) override
    {
        live = isLive;
        duration = length;
        ++playlists;
    }
    bool chunk(const Media::HlsStream::Chunk& chunk) override
    {
        std::lock_guard<std::mutex> locker(lock);
        got.push_back({ chunk.init, std::string(chunk.data, chunk.data + chunk.size), chunk.sequence, chunk.start });
        return true;
    }
    double ahead() override { return 0; }
    void failed(int status, const std::string&, const std::string&, const std::string& message) override
    {
        std::lock_guard<std::mutex> locker(lock);
        failure = std::to_string(status) + " " + message;
    }
    void ended() override { done = true; }

    std::mutex lock;
    std::vector<Got> got;
    std::string names;
    std::string failure;
    bool live { false };
    double duration { 0 };
    int playlists { 0 };
    std::atomic<bool> done { false };
};

void playlistVod()
{
    printf("HlsStream: a VOD\n");
    PlaylistServer server(false);
    // The second start gets the master in the other order, and the same variant for the same index.
    for (int round = 0; round < 2; ++round) {
        PlaylistCollector collector;
        Media::HlsStream stream(server, collector, 100, 720);
        stream.start("https://fake/master.m3u8", 3.5, 1);
        for (int wait = 0; wait < 50 && !collector.done; ++wait)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        stream.stop();
        check(collector.done && collector.failure.empty(), "ended, no failure");
        check(!collector.live && collector.duration == 10, "not live, 10 s long");
        check(collector.names == "720p60 480p ", "variants highest first, whatever order the master had");
        auto& got = collector.got;
        check(got.size() == 8 && got[0].init && got[0].body == "b/init-b.mp4", "480p asked for: its init, then segments");
        check(got.size() > 1 && got[1].sequence == 3 && got[1].start == 3, "starts at the segment holding 3.5 s, which starts at 3 s");
        check(!got.empty() && got.back().sequence == 9, "runs to the last segment");
    }
}

void playlistEvent()
{
    printf("HlsStream: an EVENT playlist\n");
    PlaylistServer server(true);
    PlaylistCollector collector;
    Media::HlsStream stream(server, collector, 100, 720);
    stream.start("https://fake/master.m3u8", 3.5, 0);
    for (int wait = 0; wait < 80 && !collector.done; ++wait)
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    stream.stop();
    check(collector.done && collector.failure.empty(), "ended once the playlist did");
    check(!collector.live, "not live, so it can be sought");
    check(collector.duration == 12 && collector.playlists > 1, "the client heard it grow to 12 s");
    auto& got = collector.got;
    check(got.size() > 1 && got[1].sequence == 3, "starts at the segment holding 3.5 s, not near the end");
    bool inOrder = true;
    for (size_t index = 2; index < got.size(); ++index)
        inOrder = inOrder && got[index].sequence == got[index - 1].sequence + 1;
    check(inOrder && !got.empty() && got.back().sequence == 11, "every segment once, in order, to the last");
}

// Seeks around a VOD from the captured playlists, to the end and back to the start.
void vodSeeks(const Fixture& fixture)
{
    printf("VOD: seeks and the end\n");
    auto owned = vodFetcher(fixture);
    auto& fetcher = *owned;
    Media::FfmpegBackend backend(quietOptions(), std::move(owned), std::make_unique<FakeRangeFetcher>());
    Screen screen(backend);
    unsigned failed = FakeDecoder::failures();

    backend.load(fixture.master.url, 0);
    backend.play();
    double off = landing(backend, 0);
    auto status = backend.status();
    printf("  duration %.3f s, EXTINF sum %.3f s\n", status.duration, fixture.duration);
    check(std::fabs(status.duration - fixture.duration) < 0.001, "duration is the sum of the EXTINFs");
    check(off <= kClose, "playing starts at 0");
    // 1080p60 is past the pixel rate the options allow.
    check(status.qualities.size() == 5, "five qualities");
    printf("  picked %s\n", status.quality >= 0 && status.quality < int(status.qualities.size()) ? status.qualities[status.quality].name.c_str() : "?");
    sleepFor(2);
    status = backend.status();
    printf("  after 2 s: %.3f s, %u pictures\n", status.currentTime, screen.pictures());
    check(std::fabs(status.currentTime - 2) < 0.3, "the clock runs");
    check(screen.pictures() >= 30, "pictures went up");
    auto media = backend.mediaStatus();
    check(media.hasVideo && media.hasAudio && media.presenting, "video and audio, with a picture up");
    check(media.seekGeneration == 0, "no seeks landed yet");

    unsigned seeks = 0;
    for (double target : { 35.0, 12.0, 60.0, fixture.duration - 1 }) {
        backend.seek(target);
        ++seeks;
        off = landing(backend, target);
        printf("  seek to %.0f: %.3f s off\n", target, off);
        check(off <= kClose, "a seek lands within 0.1 s");
        bool landed = waitFor([&] { return backend.mediaStatus().seekGeneration == seeks; }, 5);
        sleepFor(0.2);
        media = backend.mediaStatus();
        check(landed && media.seekGeneration == seeks, "the seek bumps the generation once");
        check(media.hasVideo && media.hasAudio, "video and audio stay known across it");
        if (target < fixture.duration - 1) {
            unsigned before = screen.pictures();
            sleepFor(1);
            check(screen.pictures() > before + 10, "pictures after a seek");
        }
    }
    bool ended = waitFor([&] { return backend.status().state == State::Ended; }, 5);
    status = backend.status();
    printf("  at the end: %s at %.3f s\n", stateName(status.state), status.currentTime);
    check(ended, "the VOD ends");
    check(std::fabs(status.currentTime - fixture.duration) < 0.001, "the position is the duration at the end");

    backend.play();
    off = landing(backend, 0);
    printf("  play after the end: %.3f s off 0\n", off);
    check(off <= kClose, "play() after the end starts over from 0");
    sleepFor(1);
    check(backend.mediaStatus().seekGeneration == seeks, "and that isn't a seek of the page's");

    // A seek past the end lands on it.
    backend.seek(fixture.duration + 100);
    ended = waitFor([&] { return backend.status().state == State::Ended; }, 5);
    printf("  seek past the end: %s at %.3f s\n", stateName(backend.status().state), backend.status().currentTime);
    check(ended, "a seek past the end ends");

    printf("  %u segment requests, %u decoder contract failures, %u textures overwritten\n", fetcher.count(".mp4"),
        FakeDecoder::failures() - failed, screen.overwritten());
    check(FakeDecoder::failures() == failed, "the decoder's contract held");
    check(!screen.overwritten(), "no texture decoded into while on screen");
}

// Seeks past what's queued in a VOD playlist. The stream's thread goes on from the target's segment
// with the playlists it has: no playlist or init gets fetched again, a segment fetch in flight
// stops, a burst lands on the last seek, and the clock runs on from each landing. A quality picked
// partway goes on in it on the same thread, with its playlist fetched, and so does a seek after
// the stream has ended. With HLS_SEEK_RESTART=1 or PLAYER_SEEK_STREAM=0 (switchName=value) every
// one of them restarts and still lands.
void vodSeekInPlace(const Fixture& fixture, const char* switchName = nullptr, const char* value = nullptr)
{
    bool inPlace = !switchName;
    printf("VOD: seeks past the queue, %s%s%s\n", inPlace ? "on the stream's thread" : switchName, inPlace ? "" : "=",
        inPlace ? "" : value);
    auto owned = vodFetcher(fixture);
    auto& fetcher = *owned;
    std::vector<std::string> lines;
    if (!inPlace)
        setenv(switchName, value, 1);
    Media::FfmpegBackend backend(quietOptions(&lines), std::move(owned), std::make_unique<FakeRangeFetcher>());
    if (!inPlace)
        unsetenv(switchName);
    Screen screen(backend);
    backend.load(fixture.master.url, 0);
    backend.play();
    check(landing(backend, 0) <= kClose, "the VOD plays from 0");
    unsigned playlists = fetcher.count(".m3u8");
    unsigned inits = fetcher.count("init-0.mp4");
    auto landedHow = [&](const char* how) {
        auto found = loggedWith(lines, "landed after");
        return !found.empty() && found.back().find(how) != std::string::npos;
    };
    const char* how = inPlace ? "the stream moved on its thread" : "restarted";

    // Past the 10 s queue, then the clock runs on from the landing.
    backend.seek(300);
    double off = landing(backend, 300);
    bool said = waitFor([&] { return landedHow(how); }, 2);
    unsigned pictures = screen.pictures();
    sleepFor(1);
    double ran = backend.status().currentTime;
    printf("  seek to 300: %.3f s off, %.3f s a second later\n", off, ran);
    check(off <= kClose, "a seek past the queue lands within 0.1 s");
    check(std::fabs(ran - 301) < 0.3, "the clock runs on from the landing");
    check(screen.pictures() > pictures + 10, "pictures after it");
    check(said, "the landing line says how the seek went");

    // A seek while a segment's fetch waits stops that fetch.
    fetcher.holdSegment = 52;
    backend.seek(515);
    bool held = waitFor([&] { return fetcher.holding.load(); }, 5);
    backend.seek(200);
    off = landing(backend, 200);
    fetcher.holdSegment = -1;
    printf("  seek while segment 52 waits: held %d, %.3f s off, %u fetches stopped\n", held, off, fetcher.stopped.load());
    check(held && fetcher.stopped == 1, "the fetch waiting stops for the seek");
    check(off <= kClose, "and the seek after it lands");
    if (inPlace)
        check(!loggedWith(lines, "a fetch stopped partway").empty(), "the stream says a fetch stopped");

    // A burst lands on the last.
    unsigned generation = backend.mediaStatus().seekGeneration;
    for (double target : { 400.0, 420.0, 410.0 })
        backend.seek(target);
    off = landing(backend, 410);
    bool burst = waitFor([&] {
        auto found = loggedWith(lines, "landed after");
        return !found.empty() && found.back().find("the last of 3") != std::string::npos && found.back().find(how) != std::string::npos;
    }, 2);
    printf("  a burst of three: %.3f s off the last, generation %u\n", off, backend.mediaStatus().seekGeneration);
    check(off <= kClose, "a burst lands on its last seek");
    check(backend.mediaStatus().seekGeneration == generation + 3, "every seek of the burst counts");
    check(burst, "the landing line names the seeks before it");

    size_t onFrom = loggedWith(lines, "the stream goes on from segment").size();
    printf("  %u playlist and %u init requests after the load, %zu stream seek lines\n", fetcher.count(".m3u8") - playlists,
        fetcher.count("init-0.mp4") - inits, onFrom);
    check(fetcher.count(".m3u8") == playlists, "no seek fetches a playlist");
    if (inPlace) {
        check(fetcher.count("init-0.mp4") == inits, "no seek fetches the init again");
        check(onFrom >= 3, "the stream logs where each seek goes on from");
    } else
        check(!onFrom, "no seek moves the stream with the switch");

    // A quality picked partway goes on in it from about where it plays, with its own playlist.
    auto status = backend.status();
    int other = status.quality == 0 ? 1 : 0;
    std::string otherName = status.qualities.size() > 1 ? status.qualities[other].name : std::string();
    double at = status.currentTime;
    playlists = fetcher.count(".m3u8");
    backend.setQuality(other);
    off = landing(backend, at);
    sleepFor(0.5);
    status = backend.status();
    std::string inOther = "the stream goes on in " + otherName + " from segment";
    bool moved = !loggedWith(lines, inOther.c_str()).empty();
    printf("  quality %s picked at %.1f s: %.3f s off, %u playlists fetched, %s\n", otherName.c_str(), at, off,
        fetcher.count(".m3u8") - playlists, moved ? "in place" : "not in place");
    check(status.qualities.size() > 1 && status.quality == other && !status.autoQuality, "the pick plays");
    check(off <= 0.5 && status.state == State::Playing, "from about where it was");
    check(moved == inPlace, inPlace ? "the stream goes on in it on its thread" : "the switch restarts it instead");
    check(fetcher.count(".m3u8") == playlists + 1, "its playlist fetched once");

    // After the end the stream's thread waits for a seek, or with the switch it's gone and a seek
    // starts it over. Ended leaves it paused.
    backend.seek(fixture.duration - 1);
    bool ended = waitFor([&] { return backend.status().state == State::Ended; }, 10);
    check(ended && std::fabs(backend.status().currentTime - fixture.duration) < 0.001, "it ends at the duration");
    playlists = fetcher.count(".m3u8");
    backend.seek(100);
    backend.play();
    off = landing(backend, 100);
    said = waitFor([&] { return landedHow(how); }, 2);
    unsigned fetchedAgain = fetcher.count(".m3u8") - playlists;
    printf("  seek after the end: %.3f s off, %u playlists fetched\n", off, fetchedAgain);
    check(off <= kClose && said, inPlace ? "a seek after the end moves the waiting thread and lands" : "a seek after the end restarts the stream and lands");
    if (inPlace)
        check(!fetchedAgain, "with the playlist it kept");
    pictures = screen.pictures();
    sleepFor(1);
    check(screen.pictures() > pictures + 10, "pictures after it");

    // Played to the end again, play() starts it over from 0 the same way.
    backend.seek(fixture.duration - 1);
    ended = waitFor([&] { return backend.status().state == State::Ended; }, 10);
    backend.play();
    off = landing(backend, 0);
    printf("  play after the end: %.3f s off 0\n", off);
    check(ended && off <= kClose, "play() after the end starts over from 0");
}

// The Router's probe answers the master, and the media playlist when the stream picks the same one.
void probeReuse(const Fixture& fixture)
{
    printf("VOD: the probe's playlists\n");
    std::string error;
    Media::Probe probe;
    probe.hls = true;
    probe.master = fixture.master.body;
    Media::Hls::parseMaster(fixture.master.body, fixture.master.url, probe.variants, error);
    // The Router's pick, the first variant with avc1: 1080p60 here.
    probe.variant = 0;
    probe.mediaUrl = probe.variants[0].uri;
    probe.media = fixture.media[0].body;
    Media::Hls::parseMedia(probe.media, probe.mediaUrl, probe.playlist, error);

    for (bool tallest : { false, true }) {
        auto owned = vodFetcher(fixture);
        auto& fetcher = *owned;
        auto options = quietOptions();
        // Past 720p the stream takes the 1080p60 the probe did.
        if (tallest) {
            options.maxHeight = 1080;
            options.maxPixelRate = 0;
        }
        Media::FfmpegBackend backend(options, std::move(owned), std::make_unique<FakeRangeFetcher>());
        Screen screen(backend);
        backend.loadProbed(fixture.master.url, 0, probe);
        backend.play();
        double off = landing(backend, 0);
        backend.seek(60);
        double seekOff = landing(backend, 60);
        unsigned masters = fetcher.count(".ttvnw.net/");
        unsigned medias = fetcher.count(".m3u8") - masters;
        printf("  up to %s: %u master and %u media playlist requests over a load and a seek\n", tallest ? "1080p" : "720p", masters,
            medias);
        check(off <= kClose && seekOff <= kClose, "the probed load plays");
        check(!masters, "the probe's master answers the stream");
        check(medias == (tallest ? 0u : 1u), "a finished media playlist gets fetched at most once");
    }

    // Without a probe each playlist comes once, and the seek fetches neither again.
    auto owned = vodFetcher(fixture);
    auto& fetcher = *owned;
    Media::FfmpegBackend backend(quietOptions(), std::move(owned), std::make_unique<FakeRangeFetcher>());
    Screen screen(backend);
    backend.load(fixture.master.url, 0);
    backend.play();
    landing(backend, 0);
    backend.seek(60);
    landing(backend, 60);
    unsigned masters = fetcher.count(".ttvnw.net/");
    unsigned medias = fetcher.count(".m3u8") - masters;
    printf("  no probe: %u master and %u media playlist requests over a load and a seek\n", masters, medias);
    check(masters == 1 && medias == 1, "a seek fetches no playlist again");
}

// An EVENT playlist of 2 s segments that grows by one at each reload and ends at five.
void eventGrows(const Fixture& fixture)
{
    printf("EVENT: grows and then ends\n");
    auto cut = pieces(fixture.segment);
    check(cut.size() == 5, "the segment has five pieces");
    if (cut.size() != 5)
        return;
    auto fetcher = std::make_unique<FakeFetcher>();
    const std::string url = "https://vod.test/event/index.m3u8";
    std::atomic<unsigned> loads { 0 };
    fetcher->special = [&](const std::string& wanted) {
        Media::Response response;
        std::string name = lastName(wanted);
        if (wanted == url) {
            unsigned count = std::min(3 + loads++, 5u);
            std::string text = "#EXTM3U\n#EXT-X-VERSION:6\n#EXT-X-TARGETDURATION:2\n#EXT-X-PLAYLIST-TYPE:EVENT\n"
                               "#EXT-X-MEDIA-SEQUENCE:0\n#EXT-X-MAP:URI=\"init.mp4\"\n";
            for (unsigned index = 0; index < count; ++index)
                text += "#EXTINF:2.000,\npiece" + std::to_string(index) + ".mp4\n";
            if (count == 5)
                text += "#EXT-X-ENDLIST\n";
            response.status = 200;
            response.body.assign(text.begin(), text.end());
        } else if (name == "init.mp4") {
            response.status = 200;
            response.body = fixture.init;
        } else if (!name.compare(0, 5, "piece")) {
            response.status = 200;
            response.body = cut[atoi(name.c_str() + 5) % 5];
        }
        return response;
    };
    Media::FfmpegBackend backend(quietOptions(), std::move(fetcher), std::make_unique<FakeRangeFetcher>());
    Screen screen(backend);
    backend.load(url, 0);
    backend.play();
    double off = landing(backend, 0);
    check(off <= kClose, "the EVENT playlist plays from its start");
    auto status = backend.status();
    double first = status.duration;
    auto media = backend.mediaStatus();
    check(!media.live, "an EVENT playlist isn't live");
    bool grew = waitFor([&] { return backend.status().duration >= 10 - 0.001; }, 12);
    bool ended = waitFor([&] { return backend.status().state == State::Ended; }, 15);
    status = backend.status();
    printf("  duration %.0f s at first, %.0f s in the end, %u playlist loads, %s at %.3f s\n", first, status.duration, loads.load(),
        stateName(status.state), status.currentTime);
    check(first < 10, "the playlist starts short");
    check(grew, "the duration grows with the playlist");
    check(ended && std::fabs(status.currentTime - 10) < 0.001, "the EVENT playlist ends at its end");
}

// A segment that answers 403 gives Error with the status and the start of the body.
void segmentFails(const Fixture& fixture)
{
    printf("VOD: a segment refused\n");
    auto fetcher = vodFetcher(fixture);
    fetcher->special = [](const std::string& url) {
        Media::Response response;
        std::string name = lastName(url);
        if (name == "7.mp4" || name == "7-muted.mp4") {
            response.status = 403;
            response.body.assign(kForbidden, kForbidden + strlen(kForbidden));
        }
        return response;
    };
    Media::FfmpegBackend backend(quietOptions(), std::move(fetcher), std::make_unique<FakeRangeFetcher>());
    Screen screen(backend);
    backend.load(fixture.master.url, 62);
    backend.play();
    bool failed = waitFor([&] { return backend.status().state == State::Error; }, 15);
    auto status = backend.status();
    printf("  %s, status %d, body \"%.40s\"\n", stateName(status.state), status.error.status, status.error.body.c_str());
    check(failed && status.error.status == 403, "a refused segment is an error with its status");
    check(!status.error.body.compare(0, 20, kForbidden, 20), "the error keeps the start of the body");
    check(lastName(status.error.url) == "7.mp4" || lastName(status.error.url) == "7-muted.mp4", "the error names the segment");
}

// Picking a quality starts over where playing is on that variant.
void qualityPick(const Fixture& fixture)
{
    printf("VOD: a quality pick\n");
    auto owned = vodFetcher(fixture);
    auto& fetcher = *owned;
    Media::FfmpegBackend backend(quietOptions(), std::move(owned), std::make_unique<FakeRangeFetcher>());
    Screen screen(backend);
    backend.load(fixture.master.url, 30);
    backend.play();
    landing(backend, 30);
    sleepFor(1.5);
    auto status = backend.status();
    int pick = -1;
    for (size_t index = 0; index < status.qualities.size(); ++index) {
        if (status.qualities[index].height == 360)
            pick = static_cast<int>(index);
    }
    check(pick >= 0 && pick != status.quality, "a 360p quality to pick");
    double before = status.currentTime;
    unsigned requests = fetcher.count("/360p30/");
    backend.setQuality(pick);
    double off = landing(backend, before);
    status = backend.status();
    printf("  picked %s at %.3f s: playing again %.3f s off, %u requests for it\n",
        pick >= 0 ? status.qualities[pick].name.c_str() : "?", before, off, fetcher.count("/360p30/") - requests);
    check(off <= 0.2, "a quality pick carries on where playing was");
    check(status.quality == pick && !status.autoQuality, "the pick shows in the status");
    check(fetcher.count("/360p30/") > requests, "the pick's segments get fetched");
    backend.setQuality(-1);
    check(backend.status().autoQuality, "the choice goes back to the stream");
}

// Giving up the foreground mid-play stops the clock and the decoder, and coming back carries on.
void releaseAcquire(const Fixture& fixture)
{
    printf("VOD: release and acquire\n");
    Media::FfmpegBackend backend(quietOptions(), vodFetcher(fixture), std::make_unique<FakeRangeFetcher>());
    Screen screen(backend);
    unsigned failed = FakeDecoder::failures();
    unsigned setups = FakeDecoder::setups();
    backend.load(fixture.master.url, 100);
    backend.play();
    landing(backend, 100);
    sleepFor(2.3);

    screen.setBackground(true);
    Media::HardwareH264::shared().foregroundReleased();
    backend.foregroundReleased();
    FakeDecoder::setReachable(false);
    double released = backend.status().currentTime;
    sleepFor(1);
    auto status = backend.status();
    printf("  released at %.3f s, %.3f s a second later, %s\n", released, status.currentTime, stateName(status.state));
    check(std::fabs(status.currentTime - released) < kClose, "the clock stops without the foreground");

    FakeDecoder::setReachable(true);
    Media::HardwareH264::shared().foregroundAcquired();
    backend.foregroundAcquired();
    screen.setBackground(false);
    unsigned pictures = screen.pictures();
    bool back = waitFor([&] { return screen.pictures() > pictures; }, 3);
    double resumed = backend.status().currentTime;
    sleepFor(1.5);
    status = backend.status();
    printf("  a picture %s after the acquire, then %.3f s to %.3f s, %u setups, %u contract failures\n", back ? "came" : "never came",
        resumed, status.currentTime, FakeDecoder::setups() - setups, FakeDecoder::failures() - failed);
    check(back, "pictures come back after the acquire");
    check(std::fabs(resumed - released) < 0.2, "playing carries on from where it stopped");
    check(status.currentTime - resumed > 1, "the clock runs again");
    check(FakeDecoder::failures() == failed, "no decoder call without the foreground");
    check(!screen.overwritten(), "no texture decoded into while on screen");
}

// A call into the hardware decoder that never answers while the app has the foreground fails the
// load at the bound, so the page gets an error instead of a player that buffers for good.
void decoderStuck(const Fixture& fixture)
{
    printf("VOD: a decoder call that never answers\n");
    setenv("PLAYER_DECODE_WAIT", "0.4", 1);
    Media::FfmpegBackend backend(quietOptions(), vodFetcher(fixture), std::make_unique<FakeRangeFetcher>());
    Screen screen(backend);
    backend.load(fixture.master.url, 0);
    backend.play();
    landing(backend, 0);
    sleepFor(1);
    check(backend.status().state != Media::Backend::State::Error, "plays before the call sticks");
    FakeDecoder::holdCalls(WIIU_DECODER_CALL_EXECUTE);
    bool held = FakeDecoder::waitForHeldCall(std::chrono::milliseconds(3000));
    check(held, "an Execute is held");
    auto start = std::chrono::steady_clock::now();
    bool failed = waitFor([&] { return backend.status().state == Media::Backend::State::Error; }, 3);
    double after = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    printf("  %s %.2f s after the call stuck\n", failed ? "failed" : "never failed", after);
    check(failed && after >= 0.3 && after < 1.5, "the load fails at the bound");
    FakeDecoder::letCallsGo();
    unsetenv("PLAYER_DECODE_WAIT");
}

// A backend whose decode or audio thread doesn't start fails its loads instead of loading forever,
// and an output parked with no thread to look after it closes.
void workerStartFails(const Fixture& fixture)
{
    printf("VOD: a worker thread that doesn't start\n");
    for (const char* name : { "VOD decode", "VOD audio" }) {
        Media::Thread::failName() = name;
        Media::FfmpegBackend backend(quietOptions(), vodFetcher(fixture), std::make_unique<FakeRangeFetcher>());
        Media::Thread::failName().clear();
        backend.load(fixture.master.url, 0);
        bool failed = waitFor([&] { return backend.status().state == Media::Backend::State::Error; }, 2);
        printf("  without the %s thread: %s \"%s\"\n", name, stateName(backend.status().state), backend.status().error.message.c_str());
        check(failed && backend.status().error.message.find("threads didn't start") != std::string::npos, "the load fails");
    }
    auto output = std::make_unique<Media::AudioOutput>();
    check(output->open(48000, 2), "an output opens to park");
    Media::Thread::failName() = "Audio handoff";
    Media::AudioHandoff::shared().park(std::move(output), 48000, Media::Audio::Layout::standard(2), std::vector<int16_t>(960, 0));
    Media::Thread::failName().clear();
    check(!Media::AudioHandoff::shared().parked(), "a park with no thread closes the output");
    Media::AudioHandoff::shared().closeAll();
}

// A progressive MP4 through ranges: plays, seeks, ends, starts over, with one answer cut short.
void fileRange(const Fixture& fixture)
{
    printf("File: through Range requests\n");
    auto owned = std::make_unique<FakeRangeFetcher>();
    auto& ranges = *owned;
    ranges.file = fixture.progressive;
    ranges.url = "https://clips.test/clip.mp4";
    Media::FfmpegBackend backend(quietOptions(), std::make_unique<FakeFetcher>(), std::move(owned));
    Screen screen(backend);
    backend.load(ranges.url, 0);
    backend.play();
    double off = landing(backend, 0);
    auto status = backend.status();
    double duration = status.duration;
    printf("  %.3f s long, %zu bytes, %u pictures in the first 2 s\n", duration, ranges.file.size(), (sleepFor(2), screen.pictures()));
    check(off <= kClose, "the file plays from 0");
    check(std::fabs(duration - 10) < 0.1, "the file's duration comes from its header");
    check(backend.mediaStatus().seekable.size() == 1, "the file is seekable");
    status = backend.status();
    bool fromStart = status.buffered.size() == 1 && status.buffered[0].first < 0.1 && status.currentTime > 1;
    printf("  buffered at %.2f s: %.2f s to %.2f s\n", status.currentTime, status.buffered.empty() ? -1 : status.buffered[0].first,
        status.buffered.empty() ? -1 : status.buffered[0].second);
    check(fromStart, "buffered runs from where the file started, behind the playhead");
    for (double target : { 5.0, 1.0, duration - 1 }) {
        backend.seek(target);
        off = landing(backend, target);
        status = backend.status();
        printf("  seek to %.2f: %.3f s off, buffered from %.2f s\n", target, off, status.buffered.empty() ? -1 : status.buffered[0].first);
        check(off <= kClose, "a seek in the file lands within 0.1 s");
        check(!status.buffered.empty() && status.buffered[0].first <= target, "buffered starts at or before the seek");
    }
    bool ended = waitFor([&] { return backend.status().state == State::Ended; }, 5);
    check(ended, "the file ends");
    backend.play();
    off = landing(backend, 0);
    printf("  play after the end: %.3f s off 0, %u range requests, %u cut short\n", off, backend.fileRequests(), ranges.shortened.load());
    check(off <= kClose, "play() after the end starts the file over");
    check(ranges.shortened == 1, "one answer came back short");

    backend.load("https://clips.test/gone.mp4", 0);
    bool failed = waitFor([&] { return backend.status().state == State::Error; }, 5);
    status = backend.status();
    printf("  a missing file: %s, status %d, body \"%.20s\"\n", stateName(status.state), status.error.status, status.error.body.c_str());
    check(failed && status.error.status == 404 && !status.error.body.compare(0, 6, "<html>"), "a missing file is an error");
}

// A file whose server never sends a byte fails after openStall with the error a failed request gets,
// and says what it's doing every second before that. The stall is checked before the second's line
// in each turn, so a fail on time comes after exactly one of those lines.
void fileStuck(const Fixture& fixture)
{
    printf("File: nothing comes in\n");
    auto owned = std::make_unique<FakeRangeFetcher>();
    auto& ranges = *owned;
    ranges.file = fixture.progressive;
    ranges.url = "https://clips.test/clip.mp4";
    ranges.stuckUrl = "https://viewer:secret@clips.test/stuck.m4a?x=1";
    std::vector<std::string> lines;
    auto options = quietOptions(&lines);
    options.openStall = 2;
    Media::FfmpegBackend backend(options, std::make_unique<FakeFetcher>(), std::move(owned));
    auto began = Clock::now();
    backend.load(ranges.stuckUrl, 0);
    backend.play();
    bool failed = waitFor([&] { return backend.status().state == State::Error; }, 6);
    double took = std::chrono::duration<double>(Clock::now() - began).count();
    auto status = backend.status();
    auto has = [&](const char* text) { return !loggedWith(lines, text).empty(); };
    bool ended = waitFor([&] { return has("gave up opening"); }, 2);
    size_t seconds = loggedWith(lines, "opening, nothing played yet").size();
    printf("  failed after %.1f s and %zu progress line%s: status %d, \"%s\"\n", took, seconds, seconds == 1 ? "" : "s",
        status.error.status, status.error.message.c_str());
    check(failed && status.error.status == 0 && status.error.message.find("nothing came in 2 s") != std::string::npos,
        "a file that gets nothing fails the way a failed request does");
    check(took >= 1.9 && ended && seconds == 1, "it fails at openStall");
    check(has("opening clips.test/stuck.m4a") && has("opening, nothing played yet: 1 s, 0 reads done") && has("gave up opening"),
        "the open, the seconds waited and the end are logged");
    check(!has("viewer") && !has("secret"), "the URL's user and password stay out of the log");
    bool released = waitFor([&] { return !ranges.stuckWaiting; }, 1);
    check(released, "giving up stops the request that's waiting");

    {
        std::lock_guard<std::mutex> locker(logLock);
        lines.clear();
    }
    backend.load(ranges.url, 0);
    bool opened = waitFor([&] { return has("opened: "); }, 5);
    auto found = loggedWith(lines, "opened: ");
    std::string line = found.empty() ? std::string() : found.back();
    printf("  %s\n", line.c_str());
    check(opened && line.find("audio aac") != std::string::npos && line.find("video h264") != std::string::npos
            && line.find("first packet after") != std::string::npos,
        "a file that opens logs its streams and when its first packet came");
}

// A burst of seeks past what's read, made back to back while the reader waits on an answer, as a
// slider or a few skips send them between two polls. The file's thread moves to each without starting over, the read waiting is
// stopped once, and the last one lands. With PLAYER_SEEK_RETARGET=0 each one starts the thread over
// and the last still lands.
void fileSeekBurst(const std::vector<uint8_t>& file, bool retarget)
{
    printf("File: a burst of seeks, %s\n", retarget ? "moving the file's thread" : "PLAYER_SEEK_RETARGET=0");
    auto owned = std::make_unique<FakeRangeFetcher>();
    auto& ranges = *owned;
    ranges.file = file;
    ranges.url = "https://clips.test/clip.mp4";
    ranges.shortAnswer = 0;
    ranges.most = 32 * 1024;
    ranges.holdIn = 160 * 1024;
    std::vector<std::string> lines;
    if (!retarget)
        setenv("PLAYER_SEEK_RETARGET", "0", 1);
    Media::FfmpegBackend backend(quietOptions(&lines), std::make_unique<FakeFetcher>(), std::move(owned));
    unsetenv("PLAYER_SEEK_RETARGET");
    Screen screen(backend);
    backend.load(ranges.url, 0);
    backend.play();
    check(landing(backend, 0) <= kClose, "the file plays from 0");
    bool held = waitFor([&] { return ranges.holding.load(); }, 5);
    check(held, "the reader waits on an answer before the burst");
    auto began = Clock::now();
    for (double target : { 6.0, 8.0, 7.0, 9.0, 5.0 })
        backend.seek(target);
    double off = landing(backend, 5);
    double took = std::chrono::duration<double>(Clock::now() - began).count();
    unsigned generation = backend.mediaStatus().seekGeneration;
    size_t opened = loggedWith(lines, "opening ").size();
    size_t moved = 0;
    size_t restarted = 0;
    for (auto& line : loggedWith(lines, "landed after")) {
        bool last = line.find("the last of 5") != std::string::npos;
        moved += last && line.find("the file moved on its thread") != std::string::npos;
        restarted += last && line.find("restarted") != std::string::npos;
    }
    printf("  landed at 5 after %.0f ms, %.3f s off, generation %u, %u reads stopped, %zu opens\n", took * 1000, off, generation,
        ranges.stopped.load(), opened);
    check(off <= kClose, "the last seek of the burst lands within 0.1 s");
    check(generation == 5, "every seek of the burst counts");
    check(opened == 1, "the file opens once");
    check(retarget ? moved == 1 : restarted == 1, "the landing line names how the seek went and the seeks before it");
    sleepFor(1);
    check(screen.pictures() > 0 && backend.status().state == State::Playing, "it plays on after the burst");
}

// The voices handed out to each output, from the PCM line of the last open.
unsigned voicesPerOutput(const std::vector<std::string>& lines)
{
    unsigned channels = 0;
    for (auto& line : loggedWith(lines, "out to the voices")) {
        unsigned rate = 0;
        const char* at = strstr(line.c_str(), "PCM at ");
        if (at)
            sscanf(at, "PCM at %u Hz, %u ch", &rate, &channels);
    }
    return channels;
}

// A scrub backward through a playing file, a seek every 10 ms the way a dragged slider sends them,
// each one a session the audio loop sees. The voices open once at the first seek and once after the
// last, not at every one, and the last one lands and plays with its sound.
void fileScrub(const std::vector<uint8_t>& file)
{
    printf("File: a scrub of 20 seeks 10 ms apart\n");
    auto owned = std::make_unique<FakeRangeFetcher>();
    owned->file = file;
    owned->url = "https://clips.test/scrub.mp4";
    std::string url = owned->url;
    std::vector<std::string> lines;
    Media::FfmpegBackend backend(quietOptions(&lines), std::make_unique<FakeFetcher>(), std::move(owned));
    Screen screen(backend);
    backend.load(url, 0);
    backend.play();
    check(landing(backend, 0) <= kClose, "the file plays from 0");
    sleepFor(1);
    unsigned voices = voicesPerOutput(lines);
    unsigned before = FakeAx::acquired();
    double target = 9;
    for (unsigned index = 0; index < 20; ++index) {
        target = 9 - index * 0.3;
        backend.seek(target);
        sleepFor(0.01);
    }
    double off = landing(backend, target);
    sleepFor(0.5);
    unsigned opens = voices ? (FakeAx::acquired() - before) / voices : 0;
    double at = backend.status().currentTime;
    sleepFor(1);
    double ran = backend.status().currentTime - at;
    printf("  %u voices an output, %u opens over the scrub, landed %.3f s off %.1f, %.2f s played in the second after\n", voices, opens,
        off, target, ran);
    check(voices > 0, "the PCM line says how many voices an output takes");
    check(opens >= 1 && opens <= 2, "the voices open at most twice over the scrub");
    check(off <= kClose, "the last seek lands");
    check(std::fabs(ran - 1) < 0.2 && backend.status().state == State::Playing, "and plays on with the clock on the voices");
    check(loggedWith(lines, "stopped moving").empty(), "no voice stops moving");
}

// Voices that never move, as when AX never takes their setup: the output starts again
// kAudioStuckRestarts times, then the file plays on without sound on the system's clock with one
// line, and the next seek brings the sound back.
void fileAudioStuck(const std::vector<uint8_t>& file)
{
    printf("File: voices that never move\n");
    auto owned = std::make_unique<FakeRangeFetcher>();
    owned->file = file;
    owned->url = "https://clips.test/stuck-voices.mp4";
    std::string url = owned->url;
    std::vector<std::string> lines;
    Media::FfmpegBackend backend(quietOptions(&lines), std::make_unique<FakeFetcher>(), std::move(owned));
    Screen screen(backend);
    backend.load(url, 0);
    backend.play();
    check(landing(backend, 0) <= kClose, "the file plays from 0");
    sleepFor(0.5);
    FakeAx::stickFromNowOn(true);
    auto began = Clock::now();
    bool gaveUp = waitFor([&] { return !loggedWith(lines, "plays on without sound").empty(); }, 6);
    double took = std::chrono::duration<double>(Clock::now() - began).count();
    size_t restarts = loggedWith(lines, "so it starts again").size();
    double at = backend.status().currentTime;
    unsigned pictures = screen.pictures();
    sleepFor(1);
    auto status = backend.status();
    double ran = status.currentTime - at;
    printf("  %zu restarts, gave up after %.1f s, then %.2f s on the clock in a second, %s\n", restarts, took, ran, stateName(status.state));
    check(gaveUp && restarts == Media::PlayerTuning::kAudioStuckRestarts, "kAudioStuckRestarts restarts, then one give-up line");
    check(loggedWith(lines, "plays on without sound").size() == 1, "and no more restarts after it");
    check(std::fabs(ran - 1) < 0.2 && status.state == State::Playing, "the clock runs on the system's time");
    check(screen.pictures() > pictures + 10, "with pictures");

    FakeAx::stickFromNowOn(false);
    backend.seek(2);
    double off = landing(backend, 2);
    sleepFor(1.5);
    size_t after = loggedWith(lines, "so it starts again").size();
    check(off <= kClose && after == restarts && backend.status().state == State::Playing, "a seek brings the sound back");
}

// Voices that stop after the last packet went in: nothing is left to open the output again, so the
// rest runs on the system's time and the load ends. With video, since an audio-only file ends
// early for gapless.
void fileStuckAtEnd(const std::vector<uint8_t>& file)
{
    printf("File: voices that stop after the last packet\n");
    auto owned = std::make_unique<FakeRangeFetcher>();
    owned->file = file;
    owned->url = "https://clips.test/stuck-end.mp4";
    std::string url = owned->url;
    std::vector<std::string> lines;
    Media::FfmpegBackend backend(quietOptions(&lines), std::make_unique<FakeFetcher>(), std::move(owned));
    Screen screen(backend);
    backend.load(url, 0);
    backend.play();
    waitFor([&] { return backend.status().state == State::Playing; }, 5);
    double duration = backend.status().duration;
    // Stuck before a seek to the last 0.3 s, so every packet fits in the voices' rings.
    FakeAx::stickFromNowOn(true);
    backend.seek(duration - 0.3);
    bool ended = waitFor([&] { return backend.status().state == State::Ended; }, 8);
    FakeAx::stickFromNowOn(false);
    printf("  %s, %.2f s of %.2f s\n", stateName(backend.status().state), backend.status().currentTime, duration);
    check(!loggedWith(lines, "past its last packet").empty(), "the stop past the last packet is logged");
    check(ended, "and the load ends");
}

// preload=metadata: the load stops once the file is open and its first units are in, and play()
// reads on from there.
void fileMetadataOnly(const std::vector<uint8_t>& file)
{
    printf("File: metadata only\n");
    auto owned = std::make_unique<FakeRangeFetcher>();
    auto& ranges = *owned;
    ranges.file = file;
    ranges.url = "https://clips.test/clip.mp4";
    ranges.shortAnswer = 0;
    ranges.most = 32 * 1024;
    std::vector<std::string> lines;
    Media::FfmpegBackend backend(quietOptions(&lines), std::make_unique<FakeFetcher>(), std::move(owned));
    Screen screen(backend);
    backend.setMetadataOnly(true);
    backend.load(ranges.url, 0);
    bool holding = waitFor([&] { return !loggedWith(lines, "metadata only: holding the file").empty(); }, 5);
    unsigned answers = ranges.answers;
    sleepFor(1);
    auto status = backend.status();
    double end = status.buffered.empty() ? 0 : status.buffered[0].second;
    printf("  held after %u answers of %zu bytes, %s, %.1f s long, buffered to %.2f s\n", answers, file.size(),
        stateName(status.state), status.duration, end);
    check(holding, "the load holds once its first units are in");
    check(ranges.answers == answers, "nothing more is fetched while it holds");
    check(status.state == State::Loading && std::fabs(status.duration - 10) < 0.1, "it has the duration and stays loading");
    check(end < 2, "what's buffered is the first units only");
    backend.play();
    double off = landing(backend, 0);
    sleepFor(1);
    printf("  play: %.3f s off 0, %u answers after\n", off, ranges.answers.load());
    check(off <= kClose && ranges.answers > answers, "play() reads on and plays from 0");
    check(!loggedWith(lines, "metadata only: reading on, for play").empty(), "reading on is logged");
}

// vodtest's seeks over a file, each one made while the reader waits on a Range answer, so the
// seek stops a read partway: then the end, and play() after it.
void fileSeekMidRead(const std::vector<uint8_t>& file, const char* name)
{
    printf("File: seeks that stop a read, %s\n", name);
    auto owned = std::make_unique<FakeRangeFetcher>();
    auto& ranges = *owned;
    ranges.file = file;
    ranges.url = "https://clips.test/clip.mp4";
    ranges.shortAnswer = 0;
    ranges.most = 64 * 1024;
    // About 2 s of 720p60, so each start has a second to play before the read it stops.
    constexpr int64_t kHoldIn = 600 * 1024;
    ranges.holdIn = kHoldIn;
    std::atomic<unsigned> readsAgain { 0 };
    auto options = quietOptions();
    options.log = [&readsAgain](const std::string& line) {
        if (line.find("stopped a read partway") != std::string::npos)
            ++readsAgain;
    };
    Media::FfmpegBackend backend(std::move(options), std::make_unique<FakeFetcher>(), std::move(owned));
    Screen screen(backend);
    backend.load(ranges.url, 0);
    backend.play();
    double off = landing(backend, 0);
    check(off <= kClose, "the file plays from 0");
    double duration = backend.status().duration;
    for (double target : { 0.0, 35.0, 12.0, 60.0, duration - 1 }) {
        if (target >= duration)
            continue;
        bool held = waitFor([&] { return ranges.holding.load(); }, 5);
        ranges.holdIn = kHoldIn;
        backend.seek(target);
        off = landing(backend, target);
        auto status = backend.status();
        printf("  seek to %.2f %s: %.3f s off%s%s\n", target, held ? "during a read" : "with no read waiting", off,
            status.error.message.empty() ? "" : ", ", status.error.message.c_str());
        check(held, "the reader was waiting on an answer at the seek");
        check(off <= kClose, "a seek that stops a read lands within 0.1 s");
        sleepFor(0.5);
    }
    bool ended = waitFor([&] { return backend.status().state == State::Ended; }, 5);
    check(ended, "the file ends");
    backend.play();
    off = landing(backend, 0);
    printf("  play after the end: %.3f s off 0, %u reads stopped, %u logged, %u answers\n", off, ranges.stopped.load(),
        readsAgain.load(), ranges.answers.load());
    check(off <= kClose, "play() after the end starts the file over");
    check(readsAgain >= 2, "the seeks after stopped reads are logged");
}

// A seek made while the decode thread logs a jump to the next keyframe, with the new session's
// first read held, so the units it would pop are gone. The jump takes its unit before the log.
void fileJumpDuringSeek(const std::vector<uint8_t>& file)
{
    printf("File: a seek while a jump is logged\n");
    auto owned = std::make_unique<FakeRangeFetcher>();
    auto& ranges = *owned;
    ranges.file = file;
    ranges.url = "https://clips.test/clip.mp4";
    ranges.shortAnswer = 0;
    Media::FfmpegBackend* self = nullptr;
    std::atomic<bool> seeked { false };
    auto options = quietOptions();
    options.log = [&](const std::string& line) {
        if (line.find("jumps to the next keyframe") == std::string::npos || seeked.exchange(true))
            return;
        FakeDecoder::setDecodeTimes(std::chrono::milliseconds(2), std::chrono::milliseconds(2), std::chrono::milliseconds(2));
        ranges.holdIn = 0;
        self->seek(0);
    };
    Media::FfmpegBackend backend(std::move(options), std::make_unique<FakeFetcher>(), std::move(owned));
    self = &backend;
    Screen screen(backend);
    backend.load(ranges.url, 0);
    backend.play();
    double off = landing(backend, 0);
    check(off <= kClose, "the file plays from 0");
    FakeDecoder::setDecodeTimes(std::chrono::milliseconds(300), std::chrono::milliseconds(300), std::chrono::milliseconds(300));
    bool jumped = waitFor([&] { return seeked.load(); }, 10);
    FakeDecoder::setDecodeTimes(std::chrono::milliseconds(2), std::chrono::milliseconds(2), std::chrono::milliseconds(2));
    off = landing(backend, 0);
    unsigned before = screen.pictures();
    sleepFor(1);
    printf("  jumped %s, %.3f s off 0 after the seek, %u pictures in the next second\n", jumped ? "yes" : "no", off,
        screen.pictures() - before);
    check(jumped, "slow decodes fall behind and jump");
    check(off <= kClose && screen.pictures() > before, "the seek lands and plays");
}

// A seek made while the end of the file's flush is in the decoder. The session the seek starts
// still ends with its own flush, so the pictures held back to reorder come out at its end.
void fileSeekDuringEndFlush(const std::vector<uint8_t>& file)
{
    printf("File: a seek during the flush at the end\n");
    auto owned = std::make_unique<FakeRangeFetcher>();
    auto& ranges = *owned;
    ranges.file = file;
    ranges.url = "https://clips.test/clip.mp4";
    ranges.shortAnswer = 0;
    Media::FfmpegBackend backend(quietOptions(), std::make_unique<FakeFetcher>(), std::move(owned));
    Screen screen(backend);
    backend.load(ranges.url, 0);
    backend.play();
    double off = landing(backend, 0);
    check(off <= kClose, "the file plays from 0");
    double duration = backend.status().duration;
    FakeDecoder::holdCalls(WIIU_DECODER_CALL_FLUSH);
    backend.seek(duration - 0.5);
    bool held = FakeDecoder::waitForHeldCall(std::chrono::milliseconds(5000));
    backend.seek(duration - 2);
    sleepFor(0.3);
    unsigned flushes = FakeDecoder::flushes();
    FakeDecoder::letCallsGo();
    bool ended = waitFor([&] { return backend.status().state == State::Ended; }, 6);
    unsigned after = FakeDecoder::flushes() - flushes;
    printf("  flush held %s, ended %s, %u flushes counting the held one\n", held ? "yes" : "no", ended ? "yes" : "no", after);
    check(held, "the end's flush is held");
    check(ended && after == 2, "the seek's session ends with a flush of its own");
}

// A file whose AAC config names audio object type 0, which the demuxer passes and the decoder
// won't open. The load fails with the decoder's error rather than loading for good.
void fileBadAudioConfig(std::vector<uint8_t> file)
{
    printf("File: an audio config the decoder won't open\n");
    static const uint8_t kEsds[] = { 'e', 's', 'd', 's' };
    size_t at = std::search(file.begin(), file.end(), std::begin(kEsds), std::end(kEsds)) - file.begin() + 8;
    // Each descriptor is a tag and a size of up to four bytes, 0x80 set on all but the last.
    auto descriptor = [&](uint8_t tag) {
        if (at >= file.size() || file[at++] != tag)
            return false;
        while (at < file.size() && (file[at++] & 0x80)) { }
        return at < file.size();
    };
    // ES_Descriptor with no flags set, then DecoderConfigDescriptor, then DecoderSpecificInfo.
    bool found = descriptor(0x03) && (at += 3) && descriptor(0x04) && (at += 13) && descriptor(0x05);
    check(found, "the fixture has an AAC config");
    if (!found)
        return;
    file[at] &= 0x07;
    auto owned = std::make_unique<FakeRangeFetcher>();
    auto& ranges = *owned;
    ranges.file = std::move(file);
    ranges.url = "https://clips.test/clip.mp4";
    ranges.shortAnswer = 0;
    Media::FfmpegBackend backend(quietOptions(), std::make_unique<FakeFetcher>(), std::move(owned));
    Screen screen(backend);
    backend.load(ranges.url, 0);
    backend.play();
    bool failed = waitFor([&] { return backend.status().state == State::Error; }, 5);
    auto status = backend.status();
    printf("  %s: \"%s\"\n", stateName(status.state), status.error.message.c_str());
    check(failed && status.error.message.find("decoder didn't open") != std::string::npos, "the load fails with the decoder's error");
}

// Seeks all over a file: the middle, 0, a picture between keyframes, the last GOP, back, forward,
// and the same places again, every other one stopping a read partway, and two in a row with no
// play between. Each lands within 0.1 s and puts up pictures, and the file still ends.
void fileSeekMatrix(const std::vector<uint8_t>& file, const char* name)
{
    printf("File: seeks all over, %s\n", name);
    auto owned = std::make_unique<FakeRangeFetcher>();
    auto& ranges = *owned;
    ranges.file = file;
    ranges.url = "https://clips.test/clip.mp4";
    ranges.shortAnswer = 0;
    ranges.most = 64 * 1024;
    Media::FfmpegBackend backend(quietOptions(), std::make_unique<FakeFetcher>(), std::move(owned));
    Screen screen(backend);
    backend.load(ranges.url, 0);
    backend.play();
    check(landing(backend, 0) <= kClose, "the file plays from 0");
    double duration = backend.status().duration;
    double middle = std::floor(duration / 2);
    // The keyframes in the clips are 2 s or 4 s apart, so .3 past a whole second is never one.
    double targets[] = { middle, 0, 5.3, duration - 1, 2.7, middle + 3.3, 0, duration - 1.5, middle, 5.3 };
    double worst = 0;
    double total = 0;
    unsigned held = 0;
    for (size_t index = 0; index < std::size(targets); ++index) {
        double target = targets[index];
        bool waiting = false;
        if (index % 2 == 0) {
            // The next answer is the one held, unless the file has already been read to its end.
            ranges.holdIn = 1;
            waiting = waitFor([&] { return ranges.holding.load(); }, 3);
            held += waiting;
        }
        ranges.holdIn = -1;
        unsigned before = screen.pictures();
        auto asked = Clock::now();
        backend.seek(target);
        double off = landing(backend, target);
        double took = std::chrono::duration<double>(Clock::now() - asked).count();
        bool shown = waitFor([&] { return screen.pictures() >= before + 2; }, 3);
        auto status = backend.status();
        printf("  seek to %.2f%s: %.3f s off, playing after %.0f ms%s%s\n", target, waiting ? " stopping a read" : "", off,
            took * 1000, status.error.message.empty() ? "" : ", ", status.error.message.c_str());
        check(off <= kClose, "a seek lands within 0.1 s");
        check(shown, "pictures come after the seek");
        worst = std::max(worst, took);
        total += took;
        // A seek into the last GOP plays out to Ended, which pauses the way a page's element does,
        // so play() starts it over before the next one.
        if (target > duration - 2) {
            check(waitFor([&] { return backend.status().state == State::Ended; }, 5), "the file ends after a seek into its last GOP");
            backend.play();
            landing(backend, 0);
        }
        sleepFor(0.3);
    }
    // Two seeks with nothing played between them, the second while the first is still landing.
    backend.seek(middle);
    sleepFor(0.01);
    backend.seek(duration - 1);
    double off = landing(backend, duration - 1);
    printf("  seek to %.2f, then %.2f 10 ms later: %.3f s off the second\n", middle, duration - 1, off);
    check(off <= kClose, "the second of two quick seeks lands");
    bool ended = waitFor([&] { return backend.status().state == State::Ended; }, 5);
    check(ended, "the file ends after two quick seeks");
    printf("  %zu seeks, %u during a read: %.0f ms to playing on average, %.0f at worst\n", std::size(targets), held,
        total * 1000 / std::size(targets), worst * 1000);
    // A file of a few seconds has been read to its end before the first seek, so only a longer one
    // has reads left to stop.
    check(held >= 3 || duration < 20, "some seeks stopped a read");
}

// An <audio> element's backend over a file with video, next to a <video> element's playing the same
// file: the sound plays, nothing takes the decoder from the video, and the video keeps its pictures.
void audioOnly(const Fixture& fixture)
{
    printf("Audio only, beside a video that plays\n");
    auto videoRanges = std::make_unique<FakeRangeFetcher>();
    videoRanges->file = fixture.progressive;
    videoRanges->url = "https://clips.test/clip.mp4";
    Media::FfmpegBackend video(quietOptions(), std::make_unique<FakeFetcher>(), std::move(videoRanges));
    Screen videoScreen(video);
    video.load("https://clips.test/clip.mp4", 0);
    video.play();
    bool picture = waitFor([&] { return videoScreen.pictures() > 0; }, 5);
    check(picture, "the video shows pictures");
    unsigned setups = FakeDecoder::setups();

    auto audioRanges = std::make_unique<FakeRangeFetcher>();
    audioRanges->file = fixture.progressive;
    audioRanges->url = "https://clips.test/clip.mp4";
    std::atomic<int> soundOnly { 0 };
    auto options = quietOptions();
    options.log = [&soundOnly](const std::string& line) {
        if (line == "sound only, video skipped unread")
            ++soundOnly;
    };
    options.audioOnly = true;
    Media::FfmpegBackend audio(std::move(options), std::make_unique<FakeFetcher>(), std::move(audioRanges));
    Screen audioScreen(audio);
    audio.load("https://clips.test/clip.mp4", 0);
    audio.play();
    bool playing = waitFor([&] { return audio.status().state == State::Playing; }, 5);
    unsigned before = videoScreen.pictures();
    sleepFor(2);
    auto status = audio.mediaStatus();
    printf("  audio: %s, %.2f s in; video: %u pictures in those 2 s, %u decoder setups since it started\n",
        stateName(status.state), status.currentTime, videoScreen.pictures() - before, FakeDecoder::setups() - setups);
    check(playing && status.currentTime > 1, "the audio-only backend plays");
    check(status.hasAudio && !status.hasVideo && !status.videoWidth && !status.videoHeight, "it has audio and reads as no video");
    check(status.presenting, "and counts as presenting once the sound is ready");
    check(!audioScreen.pictures(), "it never has a picture");
    check(FakeDecoder::setups() == setups, "the decoder wasn't set up again, so the video kept its lease");
    check(video.status().state == State::Playing && videoScreen.pictures() - before > 30, "the video kept playing, pictures and all");
    check(!videoScreen.overwritten(), "with no picture overwritten under the screen");
    check(soundOnly == 1, "the load logs that it plays the sound alone");

    audio.seek(5);
    double off = landing(audio, 5);
    check(off <= kClose, "a seek goes by the audio");
}

// A picture the decoder turns down: the sound plays alone and the load says it has no video, so
// the controls show the speaker. With PLAYER_SOUND_ONLY_FALLBACK=0 the load fails instead.
void videoRefused(const Fixture& fixture)
{
    printf("A picture the decoder turns down\n");
    FakeDecoder::setRefuseSetup(true);
    for (bool fallback : { true, false }) {
        if (!fallback)
            setenv("PLAYER_SOUND_ONLY_FALLBACK", "0", 1);
        auto ranges = std::make_unique<FakeRangeFetcher>();
        ranges->file = fixture.progressive;
        ranges->url = "https://clips.test/clip.mp4";
        std::atomic<int> soundOnly { 0 };
        auto options = quietOptions();
        options.log = [&soundOnly](const std::string& line) {
            if (line.rfind("sound only: ", 0) == 0 && line.find("picture can't decode") != std::string::npos)
                ++soundOnly;
        };
        Media::FfmpegBackend backend(std::move(options), std::make_unique<FakeFetcher>(), std::move(ranges));
        Screen screen(backend);
        backend.load("https://clips.test/clip.mp4", 0);
        backend.play();
        if (fallback) {
            bool playing = waitFor([&] { return backend.status().state == State::Playing; }, 5);
            sleepFor(1.5);
            auto status = backend.mediaStatus();
            printf("  %s, %.2f s in, video %s\n", stateName(status.state), status.currentTime, status.hasVideo ? "yes" : "no");
            check(playing && status.state == State::Playing && status.currentTime > 1, "the sound plays on");
            check(status.hasAudio && !status.hasVideo, "and the load reads as sound with no video");
            check(!screen.pictures(), "with no picture");
            check(soundOnly == 1, "the load logs once that the sound plays alone");
            backend.seek(5);
            check(landing(backend, 5) <= kClose && !backend.mediaStatus().hasVideo, "a seek lands and the video stays dropped");
        } else {
            bool failed = waitFor([&] { return backend.status().state == State::Error; }, 5);
            check(failed && !soundOnly, "with the fallback off the load fails as before");
            unsetenv("PLAYER_SOUND_ONLY_FALLBACK");
        }
    }
    FakeDecoder::setRefuseSetup(false);
}

// A picture the decoder turns down on a VOD with a variant of fewer pixels: the stream steps down
// to it and the picture plays, with no sound-only fallback. Both variants serve the same 640x360
// segments, so the refusal is the fake decoder's first setup and the smaller one is the master's
// 320x180 rung.
void videoStepsDown(const Fixture& fixture)
{
    printf("A picture the decoder turns down, with a smaller variant to step down to\n");
    auto owned = std::make_unique<FakeFetcher>();
    const std::string master = "https://vod.test/master.m3u8";
    owned->playlists[master] = "#EXTM3U\n"
                               "#EXT-X-STREAM-INF:BANDWIDTH=3000000,RESOLUTION=1280x720,CODECS=\"avc1.4D401F,mp4a.40.2\"\n"
                               "https://vod.test/big/index.m3u8\n"
                               "#EXT-X-STREAM-INF:BANDWIDTH=500000,RESOLUTION=320x180,CODECS=\"avc1.4D401F,mp4a.40.2\"\n"
                               "https://vod.test/small/index.m3u8\n";
    owned->playlists["https://vod.test/big/index.m3u8"] = fixture.media[0].body;
    owned->playlists["https://vod.test/small/index.m3u8"] = fixture.media[0].body;
    owned->init = fixture.init;
    owned->segment = fixture.segment;
    owned->scales = timescales(fixture.init);
    auto& fetcher = *owned;
    std::vector<std::string> lines;
    Media::FfmpegBackend backend(quietOptions(&lines), std::move(owned), std::make_unique<FakeRangeFetcher>());
    Screen screen(backend);
    FakeDecoder::setRefuseSetups(1);
    backend.load(master, 30);
    backend.play();
    bool playing = waitFor([&] { return backend.status().state == State::Playing && screen.pictures() > 0; }, 8);
    sleepFor(1);
    FakeDecoder::setRefuseSetups(0);
    auto status = backend.mediaStatus();
    unsigned steppedDown = 0;
    unsigned soundOnly = 0;
    {
        std::lock_guard<std::mutex> locker(logLock);
        for (auto& line : lines) {
            if (line.rfind("stepped down: the 640x360 picture can't decode", 0) == 0)
                ++steppedDown;
            if (line.rfind("sound only: ", 0) == 0)
                ++soundOnly;
        }
    }
    printf("  %s, %.2f s in, video %s, %u pictures, %u small requests\n", stateName(status.state), status.currentTime,
        status.hasVideo ? "yes" : "no", screen.pictures(), fetcher.count("/small/"));
    check(playing && status.hasVideo && screen.pictures() > 0, "the picture plays");
    check(steppedDown == 1 && soundOnly == 0, "the load logs one step down and no sound-only fallback");
    check(fetcher.count("/small/") > 0, "the smaller variant's playlist gets fetched");
    check(status.currentTime > 29, "it goes on from where it was");
    auto quality = backend.status();
    check(quality.autoQuality && quality.quality >= 0 && quality.quality < static_cast<int>(quality.qualities.size())
            && quality.qualities[quality.quality].height == 180,
        "the stream's own pick is the 320x180 rung");
}

// A sound file on its own, the way an <audio> element gets one: the codec the open logs is the
// file's, its length is known from the start, and all of it reaches the voices as sound.
void audioFile(const char* path, const char* codec)
{
    printf("Audio file: %s\n", path);
    auto owned = std::make_unique<FakeRangeFetcher>();
    owned->file = readFile(path);
    owned->url = std::string("https://clips.test/") + (strrchr(path, '/') ? strrchr(path, '/') + 1 : path);
    std::string url = owned->url;
    check(!owned->file.empty(), "the file reads");
    std::vector<std::string> lines;
    auto backend = std::make_unique<Media::FfmpegBackend>(quietOptions(&lines), std::make_unique<FakeFetcher>(), std::move(owned));
    auto screen = std::make_unique<Screen>(*backend);
    FakeAudio::keep();
    backend->load(url, 0);
    backend->play();
    double off = landing(*backend, 0, 5);
    double known = backend->status().duration;
    bool ended = waitFor([&] { return backend->status().state == State::Ended; }, known + 5);
    auto status = backend->status();
    screen.reset();
    backend.reset();
    // A gapless early end leaves the last of the sound to the parked output.
    waitFor([] { return !Media::AudioHandoff::shared().parked(); }, 5);
    auto pcm = FakeAudio::written();
    std::string opened;
    std::string opens;
    unsigned rate = 0;
    unsigned channels = 0;
    for (auto& line : lines) {
        if (line.find("opened: ") != std::string::npos)
            opened = line;
        if (line.find(" decoder open") != std::string::npos)
            opens += line + "; ";
        char name[8] = {};
        sscanf(line.c_str(), "audio: %7s PCM at %u Hz, %u ch", name, &rate, &channels);
    }
    int peak = 0;
    for (int16_t sample : pcm)
        peak = std::max(peak, std::abs(static_cast<int>(sample)));
    double seconds = rate && channels ? static_cast<double>(pcm.size()) / channels / rate : 0;
    printf("  %s\n  %s\n  %.3f s long at the start, %.3f s at the end, %.3f s of sound written at %u Hz %u ch, peak %d, %s\n",
        opened.c_str(), opens.c_str(), known, status.duration, seconds, rate, channels, peak, stateName(status.state));
    check(opened.find(std::string("audio ") + codec + " ") != std::string::npos, "the open logs the file's audio codec");
    const char* label = "?";
    for (auto each : { Media::AudioCodec::Aac, Media::AudioCodec::Mp3, Media::AudioCodec::Ac3, Media::AudioCodec::Eac3, Media::AudioCodec::Opus,
             Media::AudioCodec::Flac, Media::AudioCodec::Vorbis }) {
        if (!strcmp(codec, Media::codecName(each)))
            label = Media::codecLabel(each);
    }
    check(opens.find(std::string("audio: ") + label + " decoder open") == 0, "the decoder for it opens");
    check(off <= kClose, "the file plays from 0");
    check(known > 0.3 && std::fabs(known - status.duration) < 0.3, "its length is known from the start");
    check(ended, "the file ends");
    check(seconds > status.duration - 0.1 && seconds < status.duration + 0.2, "all of it is written to the voices");
    check(peak > 1000, "and it isn't silence");
}

} // namespace

// The same file twice, the second loaded as the first ends, the way a page plays an album: the
// first ends early, its output gets parked with the rest of its sound, the second takes it over,
// and no voice runs out of sound between the two.
void gapless(const char* path)
{
    printf("Gapless: %s twice\n", path);
    // The test files are short, and the switch is read as each backend starts.
    setenv("PLAYER_GAPLESS_SHORTEST", "0", 1);
    std::vector<uint8_t> file = readFile(path);
    std::string url = "https://clips.test/gapless";
    std::vector<std::string> lines;
    auto make = [&] {
        auto ranges = std::make_unique<FakeRangeFetcher>();
        ranges->file = file;
        ranges->url = url;
        return std::make_unique<Media::FfmpegBackend>(quietOptions(&lines), std::make_unique<FakeFetcher>(), std::move(ranges));
    };
    FakeAudio::keep();
    auto first = make();
    first->load(url, 0);
    first->play();
    landing(*first, 0, 5);
    double known = first->status().duration;
    bool ended = waitFor([&] { return first->status().state == State::Ended; }, known + 5);
    first.reset();
    bool parked = Media::AudioHandoff::shared().parked();
    auto second = make();
    second->load(url, 0);
    second->play();
    bool taken = waitFor([] { return !Media::AudioHandoff::shared().parked(); }, 5);
    bool playing = waitFor([&] { return second->status().state == State::Playing; }, 5);
    double at = second->mediaStatus().currentTime;
    bool secondEnded = waitFor([&] { return second->status().state == State::Ended; }, known + 5);
    // A looping element seeks to 0 at its end, and takes its own tail over.
    second->seek(0);
    second->play();
    bool looped = waitFor([] { return !Media::AudioHandoff::shared().parked(); }, 5)
        && waitFor([&] { return second->status().state == State::Ended; }, known + 5);
    second.reset();
    unsetenv("PLAYER_GAPLESS_SHORTEST");
    waitFor([] { return !Media::AudioHandoff::shared().parked(); }, 5);
    auto pcm = FakeAudio::written();
    auto runOuts = FakeAudio::underruns();
    unsigned opens = 0;
    unsigned earlyEnds = 0;
    unsigned takeOvers = 0;
    unsigned rate = 0;
    unsigned channels = 0;
    for (auto& line : lines) {
        char name[8] = {};
        if (sscanf(line.c_str(), "audio: %7s PCM at %u Hz, %u ch", name, &rate, &channels) == 3)
            ++opens;
        if (line.rfind("gapless: ", 0) == 0)
            printf("  %s\n", line.c_str());
        earlyEnds += line.rfind("gapless: ended ", 0) == 0;
        takeOvers += line.rfind("gapless: took over", 0) == 0;
    }
    size_t frames = channels ? pcm.size() / channels : 0;
    size_t inside = 0;
    for (size_t runOut : runOuts)
        inside += runOut + 64 < frames;
    double seconds = rate ? static_cast<double>(frames) / rate : 0;
    printf("  %.3f s each, %.3f s written, %u output opens, %zu run-outs before the end, second at %.2f s once playing\n", known,
        seconds, opens, inside, at);
    check(ended && earlyEnds >= 1, "the first ends early");
    check(parked, "its output gets parked when it goes");
    check(taken && takeOvers == 2 && opens == 1, "the second takes it over instead of opening one, and again after a seek to 0");
    check(playing && secondEnded && at >= 0, "and plays to its end from 0");
    check(looped, "the seek plays to the end again");
    check(seconds > 3 * known - 0.1 && seconds < 3 * known + 0.2, "both files' sound is written, and the second's again");
    check(!inside, "with no voice running out between them");
}

// Video that runs a second past its sound: every picture shows, then the load ends.
void videoTail(const char* path)
{
    printf("File: video past the sound's end, %s\n", path);
    auto owned = std::make_unique<FakeRangeFetcher>();
    owned->file = readFile(path);
    owned->url = "https://clips.test/video-tail.mp4";
    check(!owned->file.empty(), "the file reads");
    Media::FfmpegBackend backend(quietOptions(), std::make_unique<FakeFetcher>(), std::move(owned));
    Screen screen(backend);
    backend.load("https://clips.test/video-tail.mp4", 0);
    backend.play();
    bool playing = waitFor([&] { return backend.status().state == State::Playing; }, 5);
    auto began = Clock::now();
    bool ended = waitFor([&] { return backend.status().state == State::Ended; }, 10);
    double took = std::chrono::duration<double>(Clock::now() - began).count();
    sleepFor(0.1);
    printf("  ended %.2f s after it started playing, %u pictures of 40\n", took, screen.pictures());
    check(playing && ended, "it plays and ends");
    check(took >= 3.5, "the end waits for the last picture, not the sound's end at 3 s");
    check(screen.pictures() >= 38, "the pictures past the sound show");
}

// A file with one keyframe in 8 s at 8 Mbit/s under PLAYER_READAHEAD_MB=1: what's kept for a
// resume after HOME is dropped once it passes half the cap, and with PLAYER_FILE_START_AHEAD=4 the
// cap still lets 4 s in, so the load starts.
void longGop(const char* path)
{
    printf("File: one long group of pictures under a 1 MB cap, %s\n", path);
    auto file = readFile(path);
    check(!file.empty(), "the file reads");
    setenv("PLAYER_READAHEAD_MB", "1", 1);
    {
        auto owned = std::make_unique<FakeRangeFetcher>();
        owned->file = file;
        owned->url = "https://clips.test/long-gop.mp4";
        std::vector<std::string> lines;
        Media::FfmpegBackend backend(quietOptions(&lines), std::make_unique<FakeFetcher>(), std::move(owned));
        Screen screen(backend);
        backend.load("https://clips.test/long-gop.mp4", 0);
        backend.play();
        bool playing = waitFor([&] { return backend.status().state == State::Playing; }, 8);
        bool dropped = waitFor([&] { return !loggedWith(lines, "dropped the units since the last keyframe").empty(); }, 5);
        auto found = loggedWith(lines, "dropped the units since the last keyframe");
        printf("  %s\n", found.empty() ? "no drop line" : found[0].c_str());
        check(playing, "it plays");
        check(dropped && found.size() == 1, "the units since the keyframe are dropped once, past 0.5 MB");
        bool pictures = waitFor([&] { return screen.pictures() > 30; }, 5);
        check(pictures, "and pictures go on showing");
    }
    setenv("PLAYER_FILE_START_AHEAD", "4", 1);
    {
        auto owned = std::make_unique<FakeRangeFetcher>();
        owned->file = file;
        owned->url = "https://clips.test/long-gop.mp4";
        Media::FfmpegBackend backend(quietOptions(), std::make_unique<FakeFetcher>(), std::move(owned));
        Screen screen(backend);
        backend.load("https://clips.test/long-gop.mp4", 0);
        backend.play();
        bool playing = waitFor([&] { return backend.status().state == State::Playing; }, 8);
        printf("  with 4 s to start: %s\n", stateName(backend.status().state));
        check(playing, "a start that needs 4 MB in starts under a 1 MB cap");
    }
    unsetenv("PLAYER_FILE_START_AHEAD");
    unsetenv("PLAYER_READAHEAD_MB");
}

int main(int argc, char** argv)
{
    if (argc == 4 && !strcmp(argv[1], "--made")) {
        videoTail(argv[2]);
        longGop(argv[3]);
        if (failures) {
            printf("%d checks failed\n", failures);
            return 1;
        }
        printf("all FfmpegBackend made-file checks passed\n");
        return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "--audio")) {
        if (argc < 4 || argc % 2) {
            fprintf(stderr, "usage: %s --audio <codec> <file> [<codec> <file>...]\n", argv[0]);
            return 2;
        }
        for (int at = 2; at + 1 < argc; at += 2)
            audioFile(argv[at + 1], argv[at]);
        if (argc > 3)
            gapless(argv[3]);
        if (failures) {
            printf("%d checks failed\n", failures);
            return 1;
        }
        printf("all FfmpegBackend audio file checks passed\n");
        return 0;
    }
    if (argc < 5) {
        fprintf(stderr, "usage: %s <playlists> <init.mp4> <segment.mp4> <progressive.mp4> [clip.mp4...]\n", argv[0]);
        return 2;
    }
    Fixture fixture;
    std::string folder = argv[1];
    fixture.master = readCaptured(folder + "/vod-master.txt");
    for (const char* name : { "360p", "480p", "720p" })
        fixture.media.push_back(readCaptured(folder + "/vod-media-" + name + ".txt"));
    fixture.init = readFile(argv[2]);
    fixture.segment = readFile(argv[3]);
    fixture.progressive = readFile(argv[4]);
    if (fixture.master.body.empty() || fixture.media[0].body.empty() || fixture.init.empty() || fixture.segment.empty()
        || fixture.progressive.empty()) {
        fprintf(stderr, "missing a playlist or a sample\n");
        return 2;
    }
    Media::Hls::MediaPlaylist playlist;
    std::string error;
    Media::Hls::parseMedia(fixture.media[0].body, fixture.media[0].url, playlist, error);
    for (auto& segment : playlist.segments)
        fixture.duration += segment.duration;

    playlistVod();
    playlistEvent();
    vodSeeks(fixture);
    vodSeekInPlace(fixture);
    vodSeekInPlace(fixture, "HLS_SEEK_RESTART", "1");
    vodSeekInPlace(fixture, "PLAYER_SEEK_STREAM", "0");
    probeReuse(fixture);
    eventGrows(fixture);
    segmentFails(fixture);
    qualityPick(fixture);
    releaseAcquire(fixture);
    decoderStuck(fixture);
    workerStartFails(fixture);
    fileRange(fixture);
    fileStuck(fixture);
    fileSeekMidRead(fixture.progressive, "the progressive VOD");
    fileJumpDuringSeek(fixture.progressive);
    fileSeekDuringEndFlush(fixture.progressive);
    fileBadAudioConfig(fixture.progressive);
    fileSeekMatrix(fixture.progressive, "the progressive VOD");
    fileSeekBurst(fixture.progressive, true);
    fileSeekBurst(fixture.progressive, false);
    fileMetadataOnly(fixture.progressive);
    fileScrub(fixture.progressive);
    fileAudioStuck(fixture.progressive);
    fileStuckAtEnd(fixture.progressive);
    for (int clip = 5; clip < argc; ++clip) {
        auto file = readFile(argv[clip]);
        check(!file.empty(), "a clip reads");
        if (!file.empty()) {
            fileSeekMidRead(file, argv[clip]);
            fileSeekMatrix(file, argv[clip]);
        }
    }
    audioOnly(fixture);
    videoRefused(fixture);
    videoStepsDown(fixture);

    if (failures) {
        printf("%d checks failed\n", failures);
        return 1;
    }
    printf("all FfmpegBackend checks passed\n");
    return 0;
}
