// Plays a file from its start to its end through FfmpegBackend on the Mac, with the console's H.264
// decoder and AX stood in for (fakes/), and says when it started, each stall and how long it took,
// and how far the media got against the wall clock. Pointed at rangeserver.py with --rate, it shows
// how the file reader copes with a link about as slow as the console's sockets were.
//   file-play <url> [<most seconds, 120 by default>]
// Exits 1 when the file never plays or doesn't reach its end in time, 0 otherwise, stalls or not.

#include "FfmpegBackend.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

namespace {

using Clock = std::chrono::steady_clock;
using State = Biscotti::Player::State;

const Clock::time_point started = Clock::now();

double elapsed()
{
    return std::chrono::duration<double>(Clock::now() - started).count();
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

} // namespace

int main(int argc, char** argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: file-play <url> [<most seconds>]\n");
        return 2;
    }
    double most = argc > 2 ? atof(argv[2]) : 120;
    Media::FfmpegBackend::Options options;
    options.userAgent = "Mozilla/5.0 (Nintendo WiiU) AppleWebKit/605.1.15 (KHTML, like Gecko)";
    options.log = [](const std::string& line) {
        // The lines about reads and stalls; the rest is the decoders and the screen.
        for (const char* start : { "file reads", "stall", "opened", "audio", "fail", "error" }) {
            if (line.find(start) != std::string::npos) {
                printf("%7.2f   backend: %s\n", elapsed(), line.c_str());
                return;
            }
        }
    };
    Media::FfmpegBackend backend(options);
    backend.load(argv[1], 0);
    backend.play();

    State last = State::Idle;
    double firstPlay = -1;
    double stallStart = 0;
    double stalled = 0;
    unsigned stalls = 0;
    Present::VideoFrame frame;
    while (elapsed() < most) {
        backend.videoFrame(frame);
        auto status = backend.status();
        if (status.state != last) {
            printf("%7.2f   %s -> %s at %.2f s\n", elapsed(), stateName(last), stateName(status.state), status.currentTime);
            if (status.state == State::Playing && firstPlay < 0)
                firstPlay = elapsed();
            if (last == State::Playing && status.state == State::Buffering) {
                ++stalls;
                stallStart = elapsed();
            }
            if (last == State::Buffering && firstPlay >= 0 && stallStart > 0) {
                stalled += elapsed() - stallStart;
                stallStart = 0;
            }
            last = status.state;
        }
        if (status.state == State::Ended || status.state == State::Error)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    auto status = backend.status();
    bool ended = status.state == State::Ended;
    printf("file-play: %s, first picture after %.2f s, %u stalls, %.1f s stalled, %.1f s of media in %.1f s\n",
        ended ? "played to the end" : stateName(status.state), firstPlay, stalls, stalled, status.currentTime, elapsed());
    return firstPlay >= 0 && ended ? 0 : 1;
}
