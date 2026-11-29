// Mac checks for HealthPublisher, what a player's audio loop leaves in Biscotti::playerHealth.
//   player-health-test

#include "PlayerHealth.h"

#include <cstdio>
#include <memory>

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

uint32_t playing()
{
    return Biscotti::playerHealth.playing.load(std::memory_order_relaxed);
}

void goneMidPlay()
{
    {
        HealthPublisher publisher;
        publisher.publish(true, true, true, 4800, 1600, 3, 0, 0);
        check(playing() == 1, "a playing player publishes playing");
    }
    check(playing() == 0, "a player that goes away mid-play clears playing");
}

void idleLeavesOthersAlone()
{
    HealthPublisher playingOne;
    playingOne.publish(true, true, true, 4800, 1600, 3, 0, 0);
    {
        HealthPublisher idle;
        idle.publish(false, true, true, 0, 0, 0, 0, 0);
    }
    check(playing() == 1, "an idle player going away leaves another's playing alone");
    playingOne.publish(false, true, true, 0, 0, 0, 0, 0);
    check(playing() == 0, "a player that stops clears playing");
}

void stoppedThenGone()
{
    auto publisher = std::make_unique<HealthPublisher>();
    publisher->publish(true, true, false, 4800, 1600, 0, 0, 0);
    publisher->publish(false, true, false, 0, 0, 0, 0, 0);
    HealthPublisher next;
    next.publish(true, true, true, 4800, 1600, 3, 0, 0);
    publisher.reset();
    check(playing() == 1, "a stopped player going away leaves the next one's playing alone");
    next.publish(false, true, true, 0, 0, 0, 0, 0);
}

// A video and an audio element at once: the audio-only one leaves the video's pictures and
// software flag alone, playing stays up until both stop, and both players' drops add up.
void twoPlayers()
{
    auto& health = Biscotti::playerHealth;
    uint32_t drops = health.drops.load();
    HealthPublisher video;
    HealthPublisher audio;
    video.publish(true, true, true, 4800, 1600, 3, 0, 2, true);
    audio.publish(true, true, false, 1000, 1600, 0, 0, 5);
    check(health.hasVideo.load() == 1 && health.picturesReady.load() == 3 && health.softwareVideo.load() == 1,
        "an audio player leaves the video's pictures and software flag");
    check(health.audioQueued.load() == 1000 && health.audioLow.load() == 1600, "the audio nearest its low mark is the one shown");
    check(health.drops.load() == drops + 7, "both players' drops add up");
    audio.publish(false, true, false, 0, 0, 0, 0, 5);
    check(playing() == 1 && health.audioQueued.load() == 4800, "one stopping leaves the other playing");
    {
        HealthPublisher gone;
        gone.publish(true, true, false, 900, 1600, 0, 0, 0);
    }
    check(playing() == 1 && health.softwareVideo.load() == 1, "one going away leaves the other playing");
    video.publish(false, true, true, 0, 0, 0, 0, 2);
    check(playing() == 0, "and with both stopped nothing plays");
}

}

int main()
{
    twoPlayers();
    goneMidPlay();
    idleLeavesOthersAlone();
    stoppedThenGone();
    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
