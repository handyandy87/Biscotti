// The whole player on the Mac against a real stream: StreamPlayer with its HLS, demuxers and AAC
// decoder as they are, and stand-ins for the console's H.264 decoder and AX (fakes/). A screen
// thread asks for a picture 60 times a second the way the console's does, and the main thread
// polls the player's status every 100 ms the way the page's binding does and acts out a script.
// It checks the player gets to playing, its time keeps up with the wall clock while it plays,
// the screen never shows a texture that's being decoded into, and the decoder only gets what it
// can take. The URL comes from a file, so its token stays out of the shell history and the log.
//   player-live <file with the URL> <seconds> [<at>:<what>[:<value>] ...]
//   player-live --fixtures <folder> <name> <seconds> <setups> <flushes> <moves> [<at>:<what>[:<value>] ...]
// With --fixtures it plays one of the stitched-ad fixtures instead, with trace on: each load of
// the media playlist gets the next of <name>-NN.m3u8, the last one again once they run out, and the
// segments come from the folder. On top of the other checks, the decoder has to be set up
// <setups> times and flushed <flushes> times, <moves> segments have to be moved to follow on,
// playing has to get to every ad and every return to live that got marked, the first picture past
// each has to go up within a frame or so of the clock, and the time has to run on with no step
// back and none forward over a poll's worth. The status poll has to see status.ad change at each
// mark reached, and never an ad that starts after the time or has run out.
// what is pause, play, seek (to value seconds, which has to leave a live stream as it was), quality
// (value, -1 for auto), load, unload, release, home, acquire or stick. release gives up the
// foreground the way the HOME menu takes it: the screen stops asking for pictures, HardwareH264 and
// the audio's voices hear ProcUI's release, and once the player has let go, the fake decoder fails
// anything that touches it until acquire. home is a release that comes while a call of kind value,
// decode.h's WIIU_DECODER_CALL_ from 1 for setup to 6 for Close, sits in the fake decoder, which
// lets it go 20 ms in: the release has to wait for it and return inside a second with no call in
// flight. stick stops the fake audio's voices where they are while they still count as playing.
// The player goes before the checks, so its end counts too.
// --sound <codecs>, right after the fixture's numbers, also checks the sound: a decoder has to open
// for each codec in the comma-separated list, in that order (AAC, AC-3, E-AC-3 as the log names
// them), each one's PCM has to reach the voices, and what the voices got can't be silence.
// Proxies come from the environment: ALL_PROXY=socks5h://127.0.0.1:1080 goes through that proxy.
// PLAYER_DUMP names a file for the units the decoder gets, StreamPlayer's dumpPath. PLAYER_REPLAY=1
// plays a file:// clip as live through ReplayFetcher, the way playertest's live pass does.

#include "FakeAudio.h"
#include "FakeDecoder.h"
#include "Fetcher.h"
#include "HardwareH264.h"
#include "ReplayFetcher.h"
#include "StreamPlayer.h"
#include "audio/Voices.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>

namespace {

using Clock = std::chrono::steady_clock;
using State = Biscotti::Player::State;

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

struct Step {
    double at { 0 };
    std::string what;
    double value { 0 };
    bool done { false };
};

// The fixtures' playlists one a load, then the last again, and their files by name.
class FixtureServer final : public Media::Fetcher {
public:
    FixtureServer(std::string folder, std::string name)
        : m_folder(std::move(folder))
        , m_name(std::move(name))
    {
    }

    Media::Response get(const std::string& url, const std::atomic<bool>&) override
    {
        std::string file = url.substr(url.rfind('/') + 1);
        file = file.substr(0, file.find('?'));
        if (file.find(".m3u8") != std::string::npos) {
            std::lock_guard<std::mutex> locker(m_lock);
            char name[128];
            snprintf(name, sizeof(name), "%s-%02u.m3u8", m_name.c_str(), m_loads);
            if (!read(name).ok()) {
                snprintf(name, sizeof(name), "%s-%02u.m3u8", m_name.c_str(), m_loads - 1);
                return read(name);
            }
            ++m_loads;
            return read(name);
        }
        return read(file);
    }

private:
    Media::Response read(const std::string& file)
    {
        Media::Response response;
        std::ifstream in(m_folder + "/" + file, std::ios::binary);
        if (!in) {
            response.status = 404;
            return response;
        }
        response.body.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        response.status = 200;
        response.total = 0.01;
        return response;
    }

    std::string m_folder;
    std::string m_name;
    std::mutex m_lock;
    unsigned m_loads { 0 };
};

// Counts from the player's trace, with --fixtures.
struct TraceCounts {
    std::mutex lock;
    unsigned marked { 0 };
    unsigned reached { 0 };
    unsigned moves { 0 };
    unsigned pictures { 0 };
    // First pictures past a mark that went up this far ahead of the clock or behind it, in ms.
    double earliest { 0 };
    double latest { 0 };
};

// What the screen thread saw.
struct ScreenCounts {
    std::mutex lock;
    unsigned pictures { 0 };
    unsigned overwritten { 0 };
    unsigned backwards { 0 };
};

} // namespace

int main(int argc, char** argv)
{
    if (argc < 3) {
        fprintf(stderr, "player-live <file with the URL> <seconds> [<at>:<what>[:<value>] ...]\n"
                        "player-live --fixtures <folder> <name> <seconds> <setups> <flushes> <moves> [<at>:<what>[:<value>] ...]\n");
        return 2;
    }
    std::string url;
    double seconds;
    int first;
    std::unique_ptr<FixtureServer> fixtures;
    unsigned wantSetups = 0;
    unsigned wantFlushes = 0;
    unsigned wantMoves = 0;
    std::string wantSound;
    if (std::string(argv[1]) == "--fixtures") {
        if (argc < 8) {
            fprintf(stderr, "player-live --fixtures <folder> <name> <seconds> <setups> <flushes> <moves>\n");
            return 2;
        }
        fixtures = std::make_unique<FixtureServer>(argv[2], argv[3]);
        url = std::string("http://fixtures/") + argv[3] + ".m3u8";
        seconds = atof(argv[4]);
        wantSetups = static_cast<unsigned>(atoi(argv[5]));
        wantFlushes = static_cast<unsigned>(atoi(argv[6]));
        wantMoves = static_cast<unsigned>(atoi(argv[7]));
        first = 8;
        if (argc > 9 && std::string(argv[8]) == "--sound") {
            wantSound = argv[9];
            first = 10;
        }
    } else {
        std::ifstream file(argv[1]);
        std::getline(file, url);
        seconds = atof(argv[2]);
        first = 3;
    }
    std::vector<Step> script;
    for (int index = first; index < argc; ++index) {
        std::stringstream words(argv[index]);
        Step step;
        std::string part;
        std::getline(words, part, ':');
        step.at = atof(part.c_str());
        std::getline(words, step.what, ':');
        if (std::getline(words, part, ':'))
            step.value = atof(part.c_str());
        script.push_back(step);
    }

    Media::StreamPlayer::Options options;
    options.userAgent = "Mozilla/5.0 (Nintendo WiiU) AppleWebKit/605.1.15 (KHTML, like Gecko)";
    auto start = Clock::now();
    auto elapsed = [&] { return std::chrono::duration<double>(Clock::now() - start).count(); };
    TraceCounts traced;
    // The codecs whose decoders opened, and whose PCM went out, in order.
    std::string soundOpened;
    std::string soundOut;
    if (!wantSound.empty())
        FakeAudio::keep();
    options.log = [&](const std::string& line) {
        printf("%7.2f   player: %s\n", elapsed(), line.c_str());
        if (!fixtures)
            return;
        std::lock_guard<std::mutex> locker(traced.lock);
        if (line.rfind("audio: ", 0) == 0) {
            size_t open = line.find(" decoder open");
            size_t out = line.find(" PCM at ");
            if (open != std::string::npos)
                soundOpened += (soundOpened.empty() ? "" : ",") + line.substr(7, open - 7);
            if (out != std::string::npos)
                soundOut += (soundOut.empty() ? "" : ",") + line.substr(7, out - 7);
        }
        traced.marked += line.find(" marked at ") != std::string::npos && line.find(" fetched ") != std::string::npos;
        traced.reached += line.find(" playing at ") != std::string::npos || line.find(" live again at ") != std::string::npos;
        traced.moves += line.find(" moved ") != std::string::npos && line.find(" to follow on ") != std::string::npos;
        size_t from = line.find(" from it");
        if (line.find("first picture past") != std::string::npos && from != std::string::npos) {
            size_t sign = line.rfind(", ", from);
            double ms = atof(line.c_str() + sign + 2);
            ++traced.pictures;
            traced.earliest = std::max(traced.earliest, ms);
            traced.latest = std::min(traced.latest, ms);
        }
    };
    if (const char* dump = getenv("PLAYER_DUMP"))
        options.dumpPath = dump;
    // It has to outlive the player.
    std::unique_ptr<Media::ReplayFetcher> replay;
    if (fixtures) {
        options.fetcher = fixtures.get();
        options.trace = true;
    } else if (const char* value = getenv("PLAYER_REPLAY"); value && atoi(value) > 0) {
        replay = std::make_unique<Media::ReplayFetcher>(url);
        std::string error;
        if (!replay->load(error)) {
            fprintf(stderr, "no replay: %s\n", error.c_str());
            return 2;
        }
        options.fetcher = replay.get();
    }
    auto player = std::make_unique<Media::StreamPlayer>(options);

    ScreenCounts counts;
    std::atomic<bool> stop { false };
    // Without the foreground the screen draws nothing.
    std::atomic<bool> background { false };
    // Bumped by each step of the script, after which pictures can go back in time.
    std::atomic<unsigned> steps { 0 };
    std::thread screen([&] {
        int shown = -1;
        unsigned generation = 0;
        double lastTime = -1e9;
        unsigned stepsSeen = 0;
        auto next = Clock::now();
        while (!stop) {
            // A picture on screen stays as it is until the next call.
            if (shown >= 0 && FakeDecoder::generation(shown) != generation) {
                std::lock_guard<std::mutex> locker(counts.lock);
                ++counts.overwritten;
                printf("FAIL: texture %d got decoded into while on screen\n", shown);
            }
            Present::VideoFrame frame;
            if (!background && player->videoFrame(frame)) {
                int texture = FakeDecoder::index(frame.luma);
                unsigned now = FakeDecoder::generation(texture);
                if (texture != shown || now != generation) {
                    double time = FakeDecoder::time(texture);
                    if (steps != stepsSeen) {
                        stepsSeen = steps;
                        lastTime = -1e9;
                    }
                    std::lock_guard<std::mutex> locker(counts.lock);
                    ++counts.pictures;
                    if (time < lastTime - 0.001)
                        ++counts.backwards;
                    lastTime = time;
                }
                shown = texture;
                generation = now;
            } else
                shown = -1;
            next += std::chrono::microseconds(16683);
            std::this_thread::sleep_until(next);
        }
    });

    printf("%7.2f   load\n", elapsed());
    player->load(url, 0);
    player->play();

    State last = State::Idle;
    double firstPlaying = -1;
    unsigned stalls = 0;
    bool failed = false;
    // Wall and media seconds across polls that found it playing both times, with the foreground,
    // since the voices and the clock stop while it's away, and steps in the media time back or too
    // far on between two of those.
    double playedWall = 0;
    double playedMedia = 0;
    unsigned timeSteps = 0;
    double lastWall = 0;
    double lastMedia = 0;
    bool lastPlaying = false;
    // What status().ad said last, how often it changed, and polls where it didn't hold together.
    Biscotti::Player::Ad lastAd;
    unsigned adChanges = 0;
    unsigned adWrong = 0;
    double reportAt = 5;
    size_t qualitiesShown = 0;
    unsigned picturesAtReport = 0;
    while (elapsed() < seconds) {
        for (auto& step : script) {
            if (step.done || elapsed() < step.at)
                continue;
            step.done = true;
            printf("%7.2f   %s %g\n", elapsed(), step.what.c_str(), step.value);
            if (step.what == "pause")
                player->pause();
            else if (step.what == "play")
                player->play();
            else if (step.what == "seek") {
                // Live can't seek, so the player stays where it was.
                auto before = player->status();
                player->seek(step.value);
                auto after = player->status();
                bool still = after.state == before.state && std::fabs(after.currentTime - before.currentTime) < 0.1;
                printf("          seek on live %s\n", still ? "does nothing" : "moved the player");
                failed = failed || !still;
            } else if (step.what == "quality")
                player->setQuality(static_cast<int>(step.value));
            else if (step.what == "load") {
                player->load(url, step.value);
                player->play();
            } else if (step.what == "unload")
                player->unload();
            else if (step.what == "release") {
                background = true;
                Media::HardwareH264::shared().foregroundReleased();
                Media::Audio::Voices::shared().foregroundReleased();
                FakeDecoder::setReachable(false);
            } else if (step.what == "home") {
                FakeDecoder::holdCalls(static_cast<int>(step.value));
                bool held = FakeDecoder::waitForHeldCall(std::chrono::seconds(5));
                background = true;
                int inFlight = -1;
                auto start = std::chrono::steady_clock::now();
                std::thread release([&] {
                    Media::HardwareH264::shared().foregroundReleased();
                    inFlight = FakeDecoder::callsInFlight();
                });
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
                FakeDecoder::letCallsGo();
                release.join();
                long waited = static_cast<long>(
                    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
                Media::Audio::Voices::shared().foregroundReleased();
                FakeDecoder::setReachable(false);
                printf("          %s, the release took %ld ms, %d calls in flight after it\n",
                    held ? "a call held" : "no call came to hold", waited, inFlight);
                failed = failed || !held || inFlight || waited >= 1000;
            } else if (step.what == "acquire") {
                FakeDecoder::setReachable(true);
                Media::HardwareH264::shared().foregroundAcquired();
                Media::Audio::Voices::shared().foregroundAcquired();
                background = false;
            } else if (step.what == "stick")
                FakeAudio::stick();
            ++steps;
            lastPlaying = false;
        }

        auto status = player->status();
        double wall = elapsed();
        if (status.qualities.size() != qualitiesShown) {
            qualitiesShown = status.qualities.size();
            for (size_t index = 0; index < status.qualities.size(); ++index) {
                auto& quality = status.qualities[index];
                printf("          quality %zu: %s, %ux%u, %u b/s\n", index, quality.name.c_str(), quality.width, quality.height,
                    quality.bandwidth);
            }
        }
        if (status.state != last) {
            printf("%7.2f   %s -> %s at %.2f s%s\n", wall, stateName(last), stateName(status.state), status.currentTime,
                status.paused ? ", paused" : "");
            if (status.state == State::Playing && firstPlaying < 0)
                firstPlaying = wall;
            if (last == State::Playing && status.state == State::Buffering)
                ++stalls;
            if (status.state == State::Error) {
                printf("          error %d: %s\n", status.error.status, status.error.message.c_str());
                failed = true;
            }
            last = status.state;
        }
        auto& ad = status.ad;
        if (ad.active != lastAd.active || ad.podPosition != lastAd.podPosition || ad.startTime != lastAd.startTime) {
            ++adChanges;
            if (ad.active)
                printf("%7.2f   status: ad %s %d of %d, %.3f s, from %.3f s, at %.3f s\n", wall,
                    ad.rollType.empty() ? "?" : ad.rollType.c_str(), ad.podPosition + 1, ad.podLength, ad.duration,
                    ad.startTime, status.currentTime);
            else
                printf("%7.2f   status: live at %.3f s\n", wall, status.currentTime);
            lastAd = ad;
        }
        // The page counts down from startTime, so it can't be ahead of the time, and a poll comes
        // before the ad's run out.
        if (ad.active && (ad.startTime > status.currentTime + 0.02
                             || (ad.duration > 0 && status.currentTime - ad.startTime > ad.duration + 0.5))) {
            ++adWrong;
            printf("FAIL: an ad from %.3f s of %.3f s at %.3f s\n", ad.startTime, ad.duration, status.currentTime);
        }

        bool playing = status.state == State::Playing && !background;
        if (playing && lastPlaying) {
            playedWall += wall - lastWall;
            playedMedia += status.currentTime - lastMedia;
            double step = status.currentTime - lastMedia;
            if (step < -0.001 || step > (wall - lastWall) + 0.1) {
                ++timeSteps;
                printf("FAIL: the time went from %.3f s to %.3f s in %.2f s\n", lastMedia, status.currentTime, wall - lastWall);
            }
        }
        lastPlaying = playing;
        lastWall = wall;
        lastMedia = status.currentTime;

        if (wall >= reportAt) {
            reportAt += 5;
            unsigned pictures;
            {
                std::lock_guard<std::mutex> locker(counts.lock);
                pictures = counts.pictures;
            }
            double end = status.buffered.empty() ? 0 : status.buffered.back().second;
            printf("%7.2f   %s at %.2f s, buffered to %.2f, quality %d%s of %zu, %ux%u, %u pictures in 5 s\n", wall,
                stateName(status.state), status.currentTime, end, status.quality, status.autoQuality ? " (auto)" : "",
                status.qualities.size(), status.videoWidth, status.videoHeight, pictures - picturesAtReport);
            picturesAtReport = pictures;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    stop = true;
    screen.join();
    player.reset();

    std::lock_guard<std::mutex> locker(counts.lock);
    double rate = playedWall > 0 ? playedMedia / playedWall : 0;
    printf("playing after %.2f s, %u stalls, media ran at %.4f of the wall clock over %.1f s, %u pictures shown, %u went "
           "backwards, %u overwritten on screen, %u decoder setups, %u decoder complaints\n",
        firstPlaying, stalls, rate, playedWall, counts.pictures, counts.backwards, counts.overwritten, FakeDecoder::setups(),
        FakeDecoder::failures());
    bool ok = !failed && firstPlaying >= 0 && !counts.overwritten && !counts.backwards && !FakeDecoder::failures()
        && (playedWall < 5 || std::fabs(rate - 1) < 0.02) && !timeSteps;
    if (fixtures) {
        std::lock_guard<std::mutex> tracedLocker(traced.lock);
        printf("fixtures: %u decoder setups (want %u), %u flushes (want %u), %u segments moved (want %u), %u marks, %u reached, "
               "%u first pictures past them, from %+.0f to %+.0f ms off the clock, %u changes to status.ad\n",
            FakeDecoder::setups(), wantSetups, FakeDecoder::flushes(), wantFlushes, traced.moves, wantMoves, traced.marked,
            traced.reached, traced.pictures, traced.latest, traced.earliest, adChanges);
        // A picture can go up late by the setup and the decoder's reorder, and early by no more than a
        // frame at 60 Hz, which the first one decoded does before anything plays.
        ok = ok && FakeDecoder::setups() == wantSetups && FakeDecoder::flushes() == wantFlushes && traced.moves == wantMoves
            && traced.marked > 0 && traced.reached == traced.marked && traced.pictures == traced.marked && traced.earliest <= 17
            && traced.latest >= -100;
        // Every mark reached changes what the page reads, bar one reached after the last poll.
        ok = ok && adChanges > 0 && adChanges <= traced.reached && adChanges + 1 >= traced.reached;
    }
    ok = ok && !adWrong;
    if (!wantSound.empty()) {
        auto pcm = FakeAudio::written();
        int peak = 0;
        for (int16_t sample : pcm)
            peak = std::max(peak, std::abs(static_cast<int>(sample)));
        std::lock_guard<std::mutex> tracedLocker(traced.lock);
        printf("sound: decoders %s (want %s), PCM out from %s, %zu samples written, peak %d\n", soundOpened.c_str(),
            wantSound.c_str(), soundOut.c_str(), pcm.size(), peak);
        ok = ok && soundOpened == wantSound && soundOut == wantSound && peak > 1000;
    }
    printf("%s\n", ok ? "OK" : "FAIL");
    return ok ? 0 : 1;
}
