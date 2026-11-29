// The apps' PagePlayer on the Mac against real Twitch streams: a live channel, then a VOD, then the
// live channel again, all through one Router, with stand-ins for the console's H.264 decoder and
// AX (fakes/). A screen thread asks for a picture 60 times a second the way the console's does.
// Live has to play with an infinite duration and keep up with the wall clock. The VOD has to play
// from 0 with the duration its playlist's EXTINFs add up to, keep up, land seeks within 0.1 s, take
// a quality pick, stand still while the app is away (the release and acquire go only to
// HardwareH264, the way ProcUI's do) and end. Each load's router line has to name the right backend
// and carry no query. Then PLAYER_ROUTER=0 plays the live channel through StreamPlayer alone.
//   router-live <file with the live URL> <file with the VOD's URL>
// The URLs come from files, so their tokens stay out of the shell history and the log, and nothing
// here prints a URL's query. Proxies come from the environment: ALL_PROXY=socks5h://127.0.0.1:1080
// goes through that proxy.

#include "CurlFetcher.h"
#include "FakeDecoder.h"
#include "HardwareH264.h"
#include "Hls.h"
#include "PagePlayer.h"
#include "Router.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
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

// The players' and the Router's lines as they came, for the checks, printed with queries cut.
std::mutex linesLock;
std::vector<std::string> lines;

std::vector<std::string> routerLines()
{
    std::lock_guard<std::mutex> locker(linesLock);
    std::vector<std::string> out;
    for (auto& line : lines) {
        if (!line.compare(0, 8, "router: "))
            out.push_back(line);
    }
    return out;
}

class Screen {
public:
    explicit Screen(Present::VideoSource& source)
        : m_source(source)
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
            if (!m_background && m_source.videoFrame(frame)) {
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

    Present::VideoSource& m_source;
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

// Waits for Playing, polling the way the page does, and returns how far the position is from
// target then, or a large number.
double landing(Biscotti::Player& player, double target, double seconds = 30)
{
    auto asked = Clock::now();
    Biscotti::Player::Status status;
    waitFor(
        [&] {
            status = player.status();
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
double playFor(Biscotti::Player& player, double seconds, unsigned& stalls)
{
    double playedWall = 0;
    double playedMedia = 0;
    bool lastPlaying = false;
    double lastWall = elapsed();
    double lastMedia = 0;
    State last = player.status().state;
    double end = elapsed() + seconds;
    while (elapsed() < end) {
        auto status = player.status();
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

Media::PagePlayer::Options options()
{
    Media::PagePlayer::Options options;
    options.userAgent = "Mozilla/5.0 (Nintendo WiiU) AppleWebKit/605.1.15 (KHTML, like Gecko)";
    options.log = [](const std::string& line) {
        {
            std::lock_guard<std::mutex> locker(linesLock);
            lines.push_back(line);
        }
        printf("%7.2f   player: %s\n", elapsed(), redacted(line).c_str());
    };
    return options;
}

std::string pathOf(const std::string& url)
{
    std::string path = url.substr(0, url.find_first_of("?#"));
    size_t scheme = path.find("://");
    return scheme == std::string::npos ? path : path.substr(path.find('/', scheme + 3));
}

void live(Media::PagePlayer& pagePlayer, Screen& screen, const std::string& url, const char* what)
{
    printf("%7.2f   %s\n", elapsed(), what);
    auto& player = pagePlayer.player();
    size_t routed = routerLines().size();
    unsigned stalls = 0;
    player.load(url, 0);
    player.play();
    check(landing(player, 0, 15) < 1e9, "live plays");
    auto status = player.status();
    check(std::isinf(status.duration), "with an infinite duration");
    if (auto* router = pagePlayer.router()) {
        check(router->route() == Media::Router::Route::Live, "through the live backend");
        auto after = routerLines();
        check(after.size() == routed + 1 && after.back() == "router: " + pathOf(url) + " -> live (live playlist, avc1)",
            "and the log says so");
    }
    unsigned pictures = screen.pictures();
    double rate = playFor(player, 20, stalls);
    printf("%7.2f   20 s: media ran at %.4f of the wall clock, %u pictures, %u stalls\n", elapsed(), rate,
        screen.pictures() - pictures, stalls);
    check(std::fabs(rate - 1) < 0.02 && screen.pictures() - pictures > 200, "live keeps up with the wall clock");
}

void vod(Media::PagePlayer& pagePlayer, Screen& screen, const std::string& url)
{
    printf("%7.2f   VOD\n", elapsed());
    auto& player = pagePlayer.player();
    double extinfs = playlistDuration(url);
    size_t routed = routerLines().size();
    unsigned stalls = 0;
    player.load(url, 0);
    player.play();
    check(landing(player, 0) <= kClose, "the VOD plays from 0");
    check(pagePlayer.router()->route() == Media::Router::Route::Vod, "through the VOD backend");
    auto after = routerLines();
    check(after.size() == routed + 1 && after.back() == "router: " + pathOf(url) + " -> vod (ENDLIST)", "and the log says so");
    auto status = player.status();
    for (size_t index = 0; index < status.qualities.size(); ++index) {
        auto& quality = status.qualities[index];
        printf("          quality %zu: %s, %ux%u, %u b/s%s\n", index, quality.name.c_str(), quality.width, quality.height,
            quality.bandwidth, int(index) == status.quality ? " (playing)" : "");
    }
    printf("%7.2f   duration %.3f s, EXTINF sum %.3f s\n", elapsed(), status.duration, extinfs);
    check(extinfs > 0 && std::fabs(status.duration - extinfs) < 0.001, "the duration is the sum of the EXTINFs");
    unsigned pictures = screen.pictures();
    double rate = playFor(player, 15, stalls);
    printf("%7.2f   15 s: media ran at %.4f of the wall clock, %u pictures, %u stalls\n", elapsed(), rate,
        screen.pictures() - pictures, stalls);
    check(std::fabs(rate - 1) < 0.02, "the position keeps up with the wall clock");

    double duration = status.duration;
    for (double target : { 60.0, 12.0 }) {
        player.seek(target);
        check(landing(player, target) <= kClose, "a seek lands within 0.1 s");
        playFor(player, 3, stalls);
    }

    status = player.status();
    int pick = -1;
    for (size_t index = 0; index < status.qualities.size(); ++index) {
        if (status.qualities[index].height && (pick < 0 || status.qualities[index].height < status.qualities[pick].height))
            pick = static_cast<int>(index);
    }
    double before = status.currentTime;
    player.setQuality(pick);
    double off = landing(player, before);
    status = player.status();
    printf("%7.2f   picked %s, %.3f s off where it was\n", elapsed(), pick >= 0 ? status.qualities[pick].name.c_str() : "?", off);
    check(pick >= 0 && off <= 0.2 && status.quality == pick, "a quality pick carries on where playing was");
    playFor(player, 3, stalls);

    // Only HardwareH264 hears it, the way ProcUI's callbacks reach it on the console.
    screen.setBackground(true);
    Media::HardwareH264::shared().foregroundReleased();
    FakeDecoder::setReachable(false);
    double released = player.status().currentTime;
    std::this_thread::sleep_for(std::chrono::seconds(2));
    double still = player.status().currentTime;
    FakeDecoder::setReachable(true);
    Media::HardwareH264::shared().foregroundAcquired();
    screen.setBackground(false);
    pictures = screen.pictures();
    bool back = waitFor([&] { return screen.pictures() > pictures; }, 5);
    playFor(player, 3, stalls);
    status = player.status();
    printf("%7.2f   released at %.3f s, %.3f s 2 s later, %.3f s 3 s after the acquire\n", elapsed(), released, still,
        status.currentTime);
    check(std::fabs(still - released) < kClose && back && status.currentTime - still > 2,
        "HOME through HardwareH264 alone stops the VOD's clock and it carries on after");

    player.seek(duration - 1);
    check(landing(player, duration - 1) <= kClose, "a seek to a second before the end");
    bool ended = waitFor([&] { return player.status().state == State::Ended; }, 10);
    status = player.status();
    printf("%7.2f   %s at %.3f s\n", elapsed(), stateName(status.state), status.currentTime);
    check(ended && std::fabs(status.currentTime - duration) < 0.001, "the VOD ends at its duration");
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: %s <file with the live URL> <file with the VOD's URL>\n", argv[0]);
        return 2;
    }
    std::string liveUrl = readUrl(argv[1]);
    std::string vodUrl = readUrl(argv[2]);
    unsigned failed = FakeDecoder::failures();
    {
        Media::PagePlayer pagePlayer(options());
        check(pagePlayer.router() != nullptr, "the Router by default");
        Screen screen(pagePlayer.videoSource());
        live(pagePlayer, screen, liveUrl, "live");
        vod(pagePlayer, screen, vodUrl);
        live(pagePlayer, screen, liveUrl, "live again");
        pagePlayer.player().unload();
        check(!screen.overwritten(), "no texture was overwritten");
    }
    {
        setenv("PLAYER_ROUTER", "0", 1);
        Media::PagePlayer pagePlayer(options());
        check(pagePlayer.router() == nullptr, "PLAYER_ROUTER=0 leaves the Router out");
        Screen screen(pagePlayer.videoSource());
        size_t routed = routerLines().size();
        auto& player = pagePlayer.player();
        player.load(liveUrl, 0);
        player.play();
        check(landing(player, 0, 15) < 1e9 && std::isinf(player.status().duration), "and StreamPlayer plays live alone");
        check(routerLines().size() == routed, "with no router line");
        player.unload();
    }
    bool leaked = false;
    for (auto& line : lines)
        leaked = leaked || line.find("sig=") != std::string::npos || line.find("token=") != std::string::npos;
    check(!leaked, "no line carries a token");
    check(FakeDecoder::failures() == failed, "the decoder's contract held");
    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
