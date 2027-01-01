// An HLS VOD whose video runs a second past its sound, through StreamPlayer and FfmpegBackend with
// the fake decoder and voices: each plays every picture and then ends, not at the sound's end.
//   video-tail-test <folder with tail.m3u8>

#include "FakeAudio.h"
#include "FakeDecoder.h"
#include "FfmpegBackend.h"
#include "StreamPlayer.h"

#include <atomic>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        ++failures;
}

// Returns the seconds from Playing to Ended, or -1, with the pictures shown.
double playOut(Media::Backend& player, unsigned& pictures)
{
    std::atomic<bool> stop { false };
    std::atomic<unsigned> shown { 0 };
    std::thread screen([&] {
        int last = -1;
        unsigned generation = 0;
        while (!stop) {
            Present::VideoFrame frame;
            if (player.videoFrame(frame)) {
                int texture = FakeDecoder::index(frame.luma);
                unsigned now = FakeDecoder::generation(texture);
                if (texture != last || now != generation)
                    ++shown;
                last = texture;
                generation = now;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
    });
    player.play();
    auto begin = std::chrono::steady_clock::now();
    auto playingAt = begin;
    bool playing = false;
    auto state = Biscotti::Player::State::Idle;
    while (std::chrono::steady_clock::now() - begin < std::chrono::seconds(15)) {
        state = player.status().state;
        if (state == Biscotti::Player::State::Playing && !playing) {
            playing = true;
            playingAt = std::chrono::steady_clock::now();
        }
        if (state == Biscotti::Player::State::Ended || state == Biscotti::Player::State::Error)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - playingAt).count();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    stop = true;
    screen.join();
    pictures = shown;
    return playing && state == Biscotti::Player::State::Ended ? took : -1;
}

void lastCaption(Media::Backend& player, bool afterSeek = false)
{
    auto cues = player.takeTextCues();
    if (afterSeek)
        check(cues.size() == 2 && std::isfinite(cues.front().end) && cues.front().id != cues.back().id, "the seek closes the first cue");
    check(cues.size() == (afterSeek ? 2u : 1u) && cues.back().text == "HI" && cues.back().start > 3.8 && std::isinf(cues.back().end),
        "the last picture opens one CC1 cue");
}

} // namespace

int main(int argc, char** argv)
{
    if (argc != 2) {
        fprintf(stderr, "video-tail-test <folder with tail.m3u8>\n");
        return 2;
    }
    char folder[PATH_MAX];
    if (!realpath(argv[1], folder)) {
        perror(argv[1]);
        return 2;
    }
    std::string url = std::string("file://") + folder + "/tail.m3u8";
    FakeAudio::keep();
    for (bool stream : { true, false }) {
        printf("%s\n", stream ? "StreamPlayer" : "FfmpegBackend");
        auto log = [](const std::string& line) {
            if (getenv("VIDEO_TAIL_LOG"))
                printf("    player: %s\n", line.c_str());
        };
        std::unique_ptr<Media::Backend> player;
        if (stream) {
            Media::StreamPlayer::Options options;
            options.log = log;
            player = std::make_unique<Media::StreamPlayer>(options);
        } else {
            Media::FfmpegBackend::Options options;
            options.log = log;
            player = std::make_unique<Media::FfmpegBackend>(options);
        }
        unsigned pictures = 0;
        player->load(url, 0);
        double took = playOut(*player, pictures);
        printf("  ended %.2f s after it started playing, %u pictures of 40\n", took, pictures);
        check(took >= 3.5, "the end waits for the video past the sound's end at 3 s");
        check(took < 6, "and comes once the video is out");
        check(pictures >= 36, "the pictures past the sound show");
        lastCaption(*player);
        if (!stream) {
            player->seek(2);
            check(playOut(*player, pictures) > 0, "a seek after the end plays to the end again");
            lastCaption(*player, true);
            player->load(std::string("file://") + folder + "/video-tail.mp4", 0);
            check(playOut(*player, pictures) > 0, "the file plays to the end");
            lastCaption(*player);
        }
    }
    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
