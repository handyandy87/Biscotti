// FfmpegBackend on the Mac against a real Twitch VOD, and a clip's MP4 when given one: its fetchers,
// HLS, demuxers and AAC decoder as they are, and stand-ins for the console's H.264 decoder and AX
// (fakes/). A screen thread asks for a picture 60 times a second the way the console's does. The
// VOD plays 30 s, seeks to 35, 12, 60 and a second before its end, plays to the end, starts over,
// switches quality and gives up the foreground and gets it back. The clip plays 3 s, takes vodtest's
// seeks to 0, 35, 12, 60 and a second before its end, the ones inside it, ends and starts over,
// and each Range request it makes gets logged with its answer, and checked against a copy of the
// clip when one is given, at 4 Mbit/s, about what the console reads it at. Each seek has to land
// within 0.1 s, and the duration has to be the sum of the playlist's EXTINFs, which this sums from
// its own fetch of the playlist.
//   vod-live <file with the VOD's URL, or -> [<file with the clip's URL> [<copy of the clip>]]
// The URLs come from files, so their tokens stay out of the shell history and the log, and nothing
// here prints a URL's query. Proxies come from the environment: ALL_PROXY=socks5h://127.0.0.1:1080
// goes through that proxy.

#include "CurlFetcher.h"
#include "CurlRangeFetcher.h"
#include "FakeDecoder.h"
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
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;
using State = Biscotti::Player::State;

constexpr double kClose = 0.1;

int failures = 0;
const Clock::time_point started = Clock::now();

double elapsed()
{
    return std::chrono::duration<double>(Clock::now() - started).count();
}

void check(bool ok, const char* what)
{
    printf("%7.2f   %s: %s\n", elapsed(), ok ? "ok" : "FAIL", what);
    if (!ok)
        ++failures;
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

// text with every URL's query cut off.
std::string redacted(std::string text)
{
    size_t at = 0;
    while ((at = text.find('?', at)) != std::string::npos) {
        size_t end = text.find_first_of(" \t\n\"'", at);
        text.replace(at, end == std::string::npos ? std::string::npos : end - at, "?...");
        at += 4;
    }
    return text;
}

std::string readUrl(const char* path)
{
    std::ifstream file(path);
    std::string url;
    std::getline(file, url);
    while (!url.empty() && (url.back() == '\n' || url.back() == '\r' || url.back() == ' '))
        url.pop_back();
    return url;
}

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
            std::this_thread::sleep_for(std::chrono::microseconds(16667));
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

// Waits for Playing and returns how far the position is from target then, or a large number.
double landing(Media::FfmpegBackend& backend, double target, double seconds = 30)
{
    auto asked = Clock::now();
    Biscotti::Player::Status status;
    waitFor(
        [&] {
            status = backend.status();
            return status.state == State::Playing || status.state == State::Error;
        },
        seconds);
    double took = std::chrono::duration<double>(Clock::now() - asked).count();
    if (status.state != State::Playing) {
        printf("%7.2f   never played at %.2f: %s %d %s\n", elapsed(), target, stateName(status.state), status.error.status,
            redacted(status.error.message).c_str());
        return 1e9;
    }
    double off = std::fabs(status.currentTime - target);
    printf("%7.2f   playing at %.3f s, %.3f s off %.3f, %.2f s after asking\n", elapsed(), status.currentTime, off, target, took);
    return off;
}

// Plays for seconds and returns how fast the position ran against the wall clock while playing.
double playFor(Media::FfmpegBackend& backend, double seconds, unsigned& stalls)
{
    double playedWall = 0;
    double playedMedia = 0;
    bool lastPlaying = false;
    double lastWall = elapsed();
    double lastMedia = 0;
    State last = backend.status().state;
    double end = elapsed() + seconds;
    while (elapsed() < end) {
        auto status = backend.status();
        double wall = elapsed();
        if (status.state != last) {
            printf("%7.2f   %s -> %s at %.2f s\n", wall, stateName(last), stateName(status.state), status.currentTime);
            if (last == State::Playing && status.state == State::Buffering)
                ++stalls;
            last = status.state;
        }
        bool playing = status.state == State::Playing;
        if (playing && lastPlaying) {
            playedWall += wall - lastWall;
            playedMedia += status.currentTime - lastMedia;
        }
        lastPlaying = playing;
        lastWall = wall;
        lastMedia = status.currentTime;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    return playedWall > 0 ? playedMedia / playedWall : 0;
}

// The sum of the EXTINFs in the media playlist of the master's first variant, fetched here.
double playlistDuration(const std::string& url)
{
    Media::CurlFetcher fetcher({ });
    std::atomic<bool> stop { false };
    auto response = fetcher.get(url, stop);
    std::string text(response.body.begin(), response.body.end());
    std::string error;
    std::string mediaUrl = url;
    if (Media::Hls::isMaster(text)) {
        std::vector<Media::Hls::Variant> variants;
        if (!Media::Hls::parseMaster(text, url, variants, error) || variants.empty())
            return -1;
        mediaUrl = variants[0].uri;
        response = fetcher.get(mediaUrl, stop);
        text.assign(response.body.begin(), response.body.end());
    }
    Media::Hls::MediaPlaylist playlist;
    if (!Media::Hls::parseMedia(text, mediaUrl, playlist, error))
        return -1;
    double duration = 0;
    for (auto& segment : playlist.segments)
        duration += segment.duration;
    printf("%7.2f   the playlist has %zu segments, %.3f s, %s\n", elapsed(), playlist.segments.size(), duration,
        playlist.ended ? "ended" : "not ended");
    return duration;
}

Media::FfmpegBackend::Options options()
{
    Media::FfmpegBackend::Options options;
    options.userAgent = "Mozilla/5.0 (Nintendo WiiU) AppleWebKit/605.1.15 (KHTML, like Gecko)";
    options.log = [](const std::string& line) { printf("%7.2f   backend: %s\n", elapsed(), redacted(line).c_str()); };
    return options;
}

void vod(const std::string& url)
{
    printf("%7.2f   VOD\n", elapsed());
    double extinfs = playlistDuration(url);
    Media::FfmpegBackend backend(options());
    Screen screen(backend);
    unsigned failed = FakeDecoder::failures();
    unsigned stalls = 0;

    backend.load(url, 0);
    backend.play();
    check(landing(backend, 0) <= kClose, "the VOD plays from 0");
    auto status = backend.status();
    for (size_t index = 0; index < status.qualities.size(); ++index) {
        auto& quality = status.qualities[index];
        printf("          quality %zu: %s, %ux%u, %u b/s%s\n", index, quality.name.c_str(), quality.width, quality.height,
            quality.bandwidth, int(index) == status.quality ? " (playing)" : "");
    }
    printf("%7.2f   duration %.3f s, EXTINF sum %.3f s\n", elapsed(), status.duration, extinfs);
    check(extinfs > 0 && std::fabs(status.duration - extinfs) < 0.001, "the duration is the sum of the EXTINFs");
    unsigned pictures = screen.pictures();
    double rate = playFor(backend, 30, stalls);
    printf("%7.2f   30 s: media ran at %.4f of the wall clock, %u pictures, %u stalls\n", elapsed(), rate, screen.pictures() - pictures,
        stalls);
    check(std::fabs(rate - 1) < 0.02, "the position keeps up with the wall clock");

    double duration = backend.status().duration;
    for (double target : { 35.0, 12.0, 60.0, duration - 1 }) {
        backend.seek(target);
        check(landing(backend, target) <= kClose, "a seek lands within 0.1 s");
        if (target < duration - 1)
            playFor(backend, 3, stalls);
    }
    bool ended = waitFor([&] { return backend.status().state == State::Ended; }, 10);
    status = backend.status();
    printf("%7.2f   %s at %.3f s\n", elapsed(), stateName(status.state), status.currentTime);
    check(ended && std::fabs(status.currentTime - duration) < 0.001, "the VOD ends at its duration");

    backend.play();
    check(landing(backend, 0) <= kClose, "play() after the end starts over from 0");
    playFor(backend, 3, stalls);

    status = backend.status();
    int pick = -1;
    for (size_t index = 0; index < status.qualities.size(); ++index) {
        if (status.qualities[index].height && (pick < 0 || status.qualities[index].height < status.qualities[pick].height))
            pick = static_cast<int>(index);
    }
    double before = status.currentTime;
    backend.setQuality(pick);
    double off = landing(backend, before);
    status = backend.status();
    printf("%7.2f   picked %s, %.3f s off where it was\n", elapsed(), pick >= 0 ? status.qualities[pick].name.c_str() : "?", off);
    check(pick >= 0 && off <= 0.2 && status.quality == pick, "a quality pick carries on where playing was");
    playFor(backend, 3, stalls);

    screen.setBackground(true);
    Media::HardwareH264::shared().foregroundReleased();
    backend.foregroundReleased();
    FakeDecoder::setReachable(false);
    double released = backend.status().currentTime;
    std::this_thread::sleep_for(std::chrono::seconds(2));
    double still = backend.status().currentTime;
    FakeDecoder::setReachable(true);
    Media::HardwareH264::shared().foregroundAcquired();
    backend.foregroundAcquired();
    screen.setBackground(false);
    pictures = screen.pictures();
    bool back = waitFor([&] { return screen.pictures() > pictures; }, 5);
    playFor(backend, 3, stalls);
    status = backend.status();
    printf("%7.2f   released at %.3f s, %.3f s 2 s later, %.3f s 3 s after the acquire\n", elapsed(), released, still,
        status.currentTime);
    check(std::fabs(still - released) < kClose && back && status.currentTime - still > 2, "release and acquire carry on");
    check(FakeDecoder::failures() == failed && !screen.overwritten(), "the decoder's contract held and no texture was overwritten");
}

// CurlRangeFetcher, with each request's range and answer logged and its bytes checked against copy
// when it isn't empty.
class LoggedRanges final : public Media::RangeFetcher {
public:
    LoggedRanges(Media::CurlFetcher::Options options, std::vector<uint8_t> copy)
        : m_curl(std::move(options))
        , m_copy(std::move(copy))
    {
    }

    Media::RangeResponse getRange(const std::string& url, int64_t offset, size_t length, const std::atomic<bool>& stop) override
    {
        auto response = m_curl.getRange(url, offset, length, stop);
        const char* bytes = "";
        if (!m_copy.empty() && !response.body.empty()) {
            bool same = offset + static_cast<int64_t>(response.body.size()) <= static_cast<int64_t>(m_copy.size())
                && std::equal(response.body.begin(), response.body.end(), m_copy.begin() + offset);
            bytes = same ? ", the copy's bytes" : ", NOT the copy's bytes";
            if (!same)
                ++mismatches;
        }
        printf("%7.2f   range %lld-%lld: %d, %zu bytes, file %lld%s%s%s%s\n", elapsed(), static_cast<long long>(offset),
            static_cast<long long>(offset + static_cast<int64_t>(length) - 1), response.status, response.body.size(),
            static_cast<long long>(response.fileSize), response.newConnection ? ", new connection" : "", bytes,
            response.error.empty() ? "" : ", ", redacted(response.error).c_str());
        return response;
    }

    std::atomic<unsigned> mismatches { 0 };

private:
    Media::CurlRangeFetcher m_curl;
    std::vector<uint8_t> m_copy;
};

void clip(const std::string& url, std::vector<uint8_t> copy)
{
    printf("%7.2f   clip\n", elapsed());
    Media::CurlFetcher::Options curl;
    curl.userAgent = options().userAgent;
    // So the reader is mostly partway through a request when a seek comes, as on the console.
    curl.rateLimit = 4e6;
    bool checked = !copy.empty();
    auto owned = std::make_unique<LoggedRanges>(curl, std::move(copy));
    auto& ranges = *owned;
    Media::FfmpegBackend backend(options(), std::make_unique<Media::CurlFetcher>(curl), std::move(owned));
    Screen screen(backend);
    unsigned failed = FakeDecoder::failures();
    backend.load(url, 0);
    backend.play();
    check(landing(backend, 0) <= kClose, "the clip plays from 0");
    auto status = backend.status();
    double duration = status.duration;
    printf("%7.2f   clip is %.3f s, %ux%u\n", elapsed(), duration, status.videoWidth, status.videoHeight);
    check(duration > 1, "the clip's header gives its duration");
    unsigned stalls = 0;
    playFor(backend, 3, stalls);
    for (double target : { 0.0, 35.0, 12.0, 60.0, duration - 1 }) {
        if (target >= duration)
            continue;
        printf("%7.2f   clip: seek to %.1f s\n", elapsed(), target);
        backend.seek(target);
        check(landing(backend, target) <= kClose, "a seek in the clip lands within 0.1 s");
        playFor(backend, 2, stalls);
    }
    bool ended = waitFor([&] { return backend.status().state == State::Ended; }, 10);
    check(ended && std::fabs(backend.status().currentTime - duration) < 0.001, "the clip ends at its duration");
    backend.play();
    check(landing(backend, 0) <= kClose, "play() after the end starts the clip over");
    printf("%7.2f   %u range requests, %u pictures\n", elapsed(), backend.fileRequests(), screen.pictures());
    if (checked)
        check(!ranges.mismatches, "every answer holds the copy's bytes");
    check(FakeDecoder::failures() == failed && !screen.overwritten(), "the decoder's contract held and no texture was overwritten");
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 2 || argc > 4) {
        fprintf(stderr, "usage: %s <file with the VOD's URL, or -> [<file with the clip's URL> [<copy of the clip>]]\n", argv[0]);
        return 2;
    }
    setvbuf(stdout, nullptr, _IOLBF, 0);
    bool noVod = !strcmp(argv[1], "-");
    std::string vodUrl = noVod ? "" : readUrl(argv[1]);
    std::string clipUrl = argc > 2 ? readUrl(argv[2]) : "";
    std::vector<uint8_t> copy;
    if (argc > 3) {
        std::ifstream in(argv[3], std::ios::binary);
        copy.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    if ((!noVod && vodUrl.empty()) || (argc > 2 && clipUrl.empty()) || (argc > 3 && copy.empty())) {
        fprintf(stderr, "no URL in the file, or no copy of the clip\n");
        return 2;
    }
    if (!noVod)
        vod(vodUrl);
    if (!clipUrl.empty())
        clip(clipUrl, std::move(copy));
    printf("%s\n", failures ? "FAIL" : "OK");
    return failures ? 1 : 0;
}
