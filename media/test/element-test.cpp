// Mac checks for ElementRouter, the player behind a page's <video> and <audio> elements: what the
// element's readyState and networkState read at each Router state, the callbacks each poll asks
// for, seeks, the position between polls, one video on the screen at a time, when the screen changes
// hands, and the audio limit.
// FakeBackend stands in for both backends, and the URLs aren't HLS, so nothing gets fetched.
//   element-test

#include "ElementRouter.h"
#include "FakeBackend.h"
#include "Fetcher.h"
#include "Router.h"
#include "ScreenOwner.h"
#include "StartRule.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <thread>

// Counts allocations while a check turns it on, for the polls' cost.
static std::atomic<bool> countingAllocations { false };
static std::atomic<unsigned> allocations { 0 };

void* operator new(std::size_t size)
{
    if (countingAllocations.load())
        allocations.fetch_add(1);
    if (void* block = std::malloc(size ? size : 1))
        return block;
    throw std::bad_alloc();
}

void operator delete(void* block) noexcept { std::free(block); }
void operator delete(void* block, std::size_t) noexcept { std::free(block); }

using namespace Media;
using Ready = ElementPlayer::ReadyState;
using Network = ElementPlayer::NetworkState;

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

class NoFetcher final : public Fetcher {
public:
    Response get(const std::string&, const std::atomic<bool>&) override
    {
        Response response;
        response.status = 404;
        return response;
    }
};

const std::string kClip = "https://clips.example/clip.mp4";

std::unique_ptr<Router> fakeRouter(FakeBackend::Record& record)
{
    return std::make_unique<Router>(std::make_unique<NoFetcher>(),
        [&record] { return std::make_unique<FakeBackend>("live", record); },
        [&record] { return std::make_unique<FakeBackend>("vod", record); });
}

// Polls the way the engine's timer does until the Router's probe is in and the state stops moving,
// and returns every change it saw.
unsigned settle(ElementRouter& player, double& now)
{
    unsigned changes = 0;
    for (int turn = 0; turn < 200; ++turn) {
        now += 0.1;
        unsigned more = player.poll(now);
        changes |= more;
        if (turn > 3 && !more && player.state().network != Network::Loading)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return changes;
}

size_t count(const FakeBackend::Record& record, const std::string& call)
{
    size_t found = 0;
    for (auto& line : record.calls)
        found += line == call;
    return found;
}

void videoLoad()
{
    printf("a video's load, play and pause\n");
    FakeBackend::Record record;
    record.fileDuration = 30;
    record.width = 1280;
    record.height = 720;
    ElementHub hub;
    ElementRouter player(fakeRouter(record), true, hub);
    double now = 0;
    check(player.state().network == Network::Empty && player.state().ready == Ready::HaveNothing, "starts empty");

    // The Router loads on a thread of its own, so the backend holds the load until the first poll is checked.
    record.holdLoads = true;
    player.takeScreen();
    player.load(kClip);
    unsigned changes = player.poll(now += 0.1);
    check(player.state().network == Network::Loading && (changes & ElementPlayer::NetworkChanged), "loading at the next poll");
    record.holdLoads = false;
    changes |= settle(player, now);
    auto& state = player.state();
    check(count(record, "vod load " + kClip + " 0 probed") == 1, "the Router loads it from 0");
    check(state.ready == Ready::HaveEnoughData && state.network == Network::Idle, "Ready with a picture: HaveEnoughData, Idle");
    check(state.duration == 30 && state.width == 1280 && state.height == 720, "duration and size");
    check(state.hasVideo && state.hasAudio && state.presenting, "video, audio and a picture up");
    unsigned wanted = ElementPlayer::NetworkChanged | ElementPlayer::ReadyChanged | ElementPlayer::DurationChanged
        | ElementPlayer::SizeChanged | ElementPlayer::CharacteristicsChanged | ElementPlayer::FirstPicture
        | ElementPlayer::SeekableChanged;
    check((changes & wanted) == wanted, "with a callback for each");
    check(!(player.poll(now += 0.1) & ElementPlayer::FirstPicture), "the first picture only once");

    player.play();
    check(!player.state().paused, "play() reads unpaused before the next poll");
    changes = player.poll(now += 0.1);
    check(!player.state().paused && player.state().network == Network::Loading, "playing: not paused, Loading");
    check(changes & ElementPlayer::NetworkChanged, "which is a network change");
    double at = player.currentTime(now);
    check(player.currentTime(now + 0.4) - at > 0.39, "the position moves between polls while it plays");
    check(player.currentTime(now + 100) == 30, "up to the duration");

    player.pause();
    check(player.state().network == Network::Loading && player.currentTime(now + 1) == at, "a pause stops it at once");
    player.poll(now += 0.1);
    check(player.state().network == Network::Idle && player.state().paused, "and reads Idle at the next poll");

    player.cancel();
    check(count(record, "vod destroyed") == 1, "a cancel drops the backend");
    check(player.poll(now += 0.1) & ElementPlayer::NetworkChanged, "and says so");
    check(player.state().network == Network::Empty, "empty again");
}

// A load the Router paused coming back from HOME reads paused and says so, and one held at rate 0
// stays playing.
void homePause()
{
    printf("paused after HOME\n");
    FakeBackend::Record record;
    record.fileDuration = 30;
    ElementHub hub;
    auto owned = fakeRouter(record);
    Router* router = owned.get();
    ElementRouter player(std::move(owned), true, hub);
    double now = 0;
    player.takeScreen();
    player.load(kClip);
    settle(player, now);
    player.play();
    player.poll(now += 0.1);
    router->foregroundReleased();
    router->foregroundAcquired();
    unsigned changes = player.poll(now += 0.1);
    check(player.state().paused && (changes & ElementPlayer::PausedItself), "back from HOME the element reads paused");
    check(!(player.poll(now += 0.1) & ElementPlayer::PausedItself), "once");
    player.play();
    player.poll(now += 0.1);
    check(!player.state().paused, "and play() plays it again");

    player.setRate(0);
    player.poll(now += 0.1);
    router->foregroundReleased();
    router->foregroundAcquired();
    changes = player.poll(now += 0.1);
    check(!player.state().paused && !(changes & ElementPlayer::PausedItself), "held at rate 0 it stays playing");
}

void rates()
{
    printf("playbackRate\n");
    FakeBackend::Record record;
    record.fileDuration = 30;
    record.maxRate = 1.5;
    ElementHub hub;
    ElementRouter player(fakeRouter(record), true, hub);
    double now = 0;
    player.setRate(2);
    player.takeScreen();
    player.load(kClip);
    unsigned changes = settle(player, now);
    check(count(record, "vod rate 2") == 1, "a rate from before the load goes to the backend");
    check(player.state().rate == 1.5 && player.state().maxRate == 1.5, "it plays at the most, 1.5, and says so");
    check(changes & ElementPlayer::RateChanged, "with a rate change");

    player.play();
    player.poll(now += 0.1);
    double at = player.currentTime(now);
    double moved = player.currentTime(now + 0.4) - at;
    check(moved > 0.59 && moved < 0.61, "the position moves at the rate between polls");

    player.setRate(0.5);
    changes = player.poll(now += 0.1);
    check(player.state().rate == 0.5 && (changes & ElementPlayer::RateChanged), "a slower rate plays at the next poll");
    check(!(player.poll(now += 0.1) & ElementPlayer::RateChanged), "and the change only says so once");

    player.cancel();
    player.poll(now += 0.1);
    player.load(kClip);
    settle(player, now);
    check(count(record, "vod rate 0.5") == 2, "the next load keeps the rate");
}

void rateZero()
{
    printf("rate 0 holds\n");
    FakeBackend::Record record;
    record.fileDuration = 30;
    record.maxRate = 2;
    ElementHub hub;
    ElementRouter player(fakeRouter(record), true, hub);
    double now = 0;
    player.takeScreen();
    player.load(kClip);
    settle(player, now);
    player.play();
    player.poll(now += 0.1);
    size_t plays = count(record, "vod play");
    size_t pauses = count(record, "vod pause");

    player.setRate(0);
    unsigned changes = player.poll(now += 0.1);
    check(count(record, "vod pause") == pauses + 1, "rate 0 pauses the backend");
    check(count(record, "vod rate 0") == 0, "and never hands it a 0");
    check(!player.state().paused, "the element is still playing");
    check(player.state().rate == 0 && (changes & ElementPlayer::RateChanged), "with a rate change to 0");
    double held = player.currentTime(now);
    check(player.currentTime(now + 3) == held, "the position stays");

    player.pause();
    player.play();
    player.poll(now += 0.1);
    check(count(record, "vod play") == plays, "a play() while held doesn't start it");
    check(!player.state().paused, "the element reads playing");

    player.setRate(1.5);
    changes = player.poll(now += 0.1);
    check(count(record, "vod rate 1.5") == 1 && count(record, "vod play") == plays + 1, "a rate again plays on");
    check(player.state().rate == 1.5 && (changes & ElementPlayer::RateChanged), "at that rate");

    player.pause();
    player.setRate(0);
    player.setRate(1);
    check(count(record, "vod play") == plays + 1 && player.state().paused, "a paused element stays paused through 0 and back");
}

void seeks()
{
    printf("seeks\n");
    FakeBackend::Record record;
    record.fileDuration = 60;
    ElementHub hub;
    ElementRouter player(fakeRouter(record), false, hub);
    double now = 0;
    player.load(kClip);
    settle(player, now);

    record.holdSeeks = true;
    player.seek(20);
    check(player.state().seeking && player.state().seekTarget == 20, "seek() reads seeking at once");
    player.seek(std::nan(""));
    check(player.state().seekTarget == 0, "a seek to NaN reads as the start");
    player.seek(20);
    unsigned changes = player.poll(now += 0.1);
    check(player.state().seeking && !(changes & ElementPlayer::Seeked), "seeking until the backend says it landed");
    check(player.currentTime(now) == 20, "the position reads the target meanwhile");
    record.holdSeeks = false;
    changes = player.poll(now += 0.1);
    check(!player.state().seeking && (changes & ElementPlayer::Seeked) && (changes & ElementPlayer::TimeChanged),
        "then seeked and timeChanged");
    check(player.state().seekTarget == 20 && player.currentTime(now) == 20, "at the target");
    check(!(player.poll(now += 0.1) & ElementPlayer::Seeked), "once");

    player.seek(5);
    player.seek(40);
    changes = player.poll(now += 0.1);
    check((changes & ElementPlayer::Seeked) && player.currentTime(now) == 40, "two seeks land together at the last");

    record.end = true;
    player.play();
    changes = player.poll(now += 0.1);
    check(player.state().ended && player.state().paused && (changes & ElementPlayer::TimeChanged),
        "the end pauses it and asks for timeChanged");
    check(player.currentTime(now) == 60, "at the duration");
}

void errors()
{
    printf("errors\n");
    FakeBackend::Record record;
    ElementHub hub;
    record.failStatus = 403;
    ElementRouter refused(fakeRouter(record), false, hub);
    double now = 0;
    refused.load(kClip);
    settle(refused, now);
    check(refused.state().network == Network::NetworkError, "an HTTP status is a network error");

    record.failStatus = 0;
    ElementRouter unreadable(fakeRouter(record), false, hub);
    unreadable.load(kClip);
    settle(unreadable, now);
    check(unreadable.state().network == Network::FormatError, "a demuxer's error before metadata is a format error");

    record.failStatus = -1;
    record.holdSeeks = true;
    record.fileDuration = 10;
    ElementRouter seeking(fakeRouter(record), false, hub);
    seeking.load(kClip);
    settle(seeking, now);
    seeking.seek(3);
    seeking.poll(now += 0.1);
    check(seeking.state().seeking, "a held seek");
    seeking.load(kClip);
    check(!seeking.state().seeking, "a new load drops it");
}

// Two videos and one screen: what the engine's VideoOwner does, by hand.
void oneScreen()
{
    printf("one video on the screen\n");
    FakeBackend::Record record;
    record.fileDuration = 30;
    record.picture = true;
    ElementHub hub;
    ElementRouter first(fakeRouter(record), true, hub);
    ElementRouter second(fakeRouter(record), true, hub);
    double now = 0;
    Present::VideoFrame frame;
    check(!hub.videoFrame(frame), "no picture with nobody on the screen");

    first.takeScreen();
    first.load(kClip);
    settle(first, now);
    first.play();
    first.poll(now += 0.1);
    check(hub.videoFrame(frame), "the first video's pictures");

    second.load(kClip + "?b");
    unsigned changes = settle(second, now);
    check(!count(record, "vod load " + kClip + "?b 0 probed"), "the second waits for the screen before it loads");
    check(second.state().ready == Ready::HaveEnoughData && second.state().network == Network::Idle,
        "and reads HaveEnoughData, Idle, so the element's play() reaches it");
    check(changes & ElementPlayer::ReadyChanged, "with a ready change");
    second.seek(4);
    check(second.poll(now += 0.1) & ElementPlayer::Seeked, "a parked seek lands at once");

    first.poll(now += 1.5);
    double left = first.currentTime(now + 0.5);
    first.park();
    second.takeScreen();
    second.play();
    changes = first.poll(now += 0.1);
    check(first.state().paused && (changes & ElementPlayer::PausedItself), "the first pauses itself");
    check(first.state().ready == Ready::HaveEnoughData && !first.state().presenting, "parked, with nothing on screen");
    check(count(record, "vod destroyed") == 1, "its backend is gone, and the decoder with it");
    check(first.currentTime(now) <= left, "it keeps where it was");
    settle(second, now);
    check(count(record, "vod load " + kClip + "?b 4 probed") == 1, "the second loads where it was sought to");
    check(count(record, "vod play") == 2, "and plays");
    check(hub.videoFrame(frame), "the screen shows the second");

    second.park();
    check(!hub.videoFrame(frame), "and nothing once it's parked too");
    first.takeScreen();
    settle(first, now);
    check(count(record, "vod load " + kClip + " 0 probed") == 2, "the first loads again when it gets the screen back");
}

void audioLimit()
{
    printf("eight audio elements\n");
    FakeBackend::Record record;
    ElementHub hub;
    std::vector<std::unique_ptr<ElementRouter>> players;
    double now = 0;
    for (unsigned index = 0; index <= ElementHub::kAudioElements; ++index) {
        players.push_back(std::make_unique<ElementRouter>(fakeRouter(record), false, hub));
        players.back()->load(kClip);
        players.back()->poll(now += 0.1);
    }
    bool loaded = true;
    for (unsigned index = 0; index < ElementHub::kAudioElements; ++index)
        loaded = loaded && players[index]->state().network != Network::FormatError;
    check(loaded, "eight load");
    check(players.back()->state().network == Network::FormatError, "the ninth fails");
    players[0]->cancel();
    players.back()->load(kClip);
    players.back()->poll(now += 0.1);
    check(players.back()->state().network != Network::FormatError, "and loads once one's canceled");
    players[1].reset();
    players[0]->load(kClip);
    players[0]->poll(now += 0.1);
    check(players[0]->state().network != Network::FormatError, "or once one's gone");
}

void pushedLoads()
{
    printf("pushed loads\n");
    FakeBackend::Record record;
    ElementHub hub;
    ElementRouter first(fakeRouter(record), true, hub);
    ElementRouter second(fakeRouter(record), true, hub);
    double now = 0;

    first.takeScreen();
    SampleSink* sink = first.loadSamples("blob:first");
    check(sink && count(record, "vod load blob:first pushed") == 1, "with the screen, the VOD backend loads with no probe");
    Track track;
    track.id = 7;
    sink->setDuration(20);
    sink->configure(track);
    Sample sample;
    sample.presentationTime = 90;
    sink->enqueue(7, sample, 90000);
    check(count(record, "vod configure 7") == 1 && count(record, "vod enqueue 7 90") == 1 && count(record, "vod duration 20") == 1,
        "and its sink passes calls on");
    check(sink->readyForMore(7), "ready for more when the backend is");
    settle(first, now);
    check(first.state().presenting, "a picture up after the load");

    SampleSink* parked = second.loadSamples("blob:second");
    check(parked && count(record, "vod load blob:second pushed") == 0, "without the screen, it waits");
    parked->setDuration(40);
    parked->configure(track);
    check(!parked->readyForMore(7) && count(record, "vod configure 7") == 1, "and its sink takes nothing");
    second.seek(12);
    second.poll(now += 0.1);

    first.park();
    second.takeScreen();
    check(count(record, "vod load blob:second pushed") == 1, "taking the screen loads it");
    check(count(record, "vod seek to 12") == 1 && count(record, "vod duration 40") == 1, "at the parked time, with the duration it was given");
    check(second.loadSamples("blob:second") == parked, "the sink stays the same one");

    FakeBackend::Record none;
    Router noVod(std::make_unique<NoFetcher>(), [&none] { return std::make_unique<FakeBackend>("live", none); }, nullptr);
    check(!noVod.loadSamples("blob:x") && noVod.status().state == Biscotti::Player::State::Error, "no VOD backend: an error");
}

// An <audio> element whose file has video, while a <video> plays: it plays the sound, reads as having
// no video, and leaves the screen and the playing video alone.
void audioOverVideo()
{
    printf("an audio element over a file with video\n");
    FakeBackend::Record videoRecord;
    videoRecord.fileDuration = 30;
    videoRecord.width = 1280;
    videoRecord.height = 720;
    FakeBackend::Record audioRecord;
    audioRecord.fileDuration = 30;
    audioRecord.width = 640;
    audioRecord.height = 360;
    audioRecord.picture = true;
    ElementHub hub;
    ElementRouter video(fakeRouter(videoRecord), true, hub);
    ElementRouter audio(fakeRouter(audioRecord), false, hub);
    double now = 0;
    video.takeScreen();
    video.load(kClip);
    settle(video, now);
    video.play();
    video.poll(now += 0.1);

    audio.load(kClip + "?audio");
    settle(audio, now);
    audio.play();
    unsigned changes = audio.poll(now += 0.1);
    auto& state = audio.state();
    check(!state.paused && state.network == Network::Loading && state.hasAudio, "the audio element plays");
    check(!state.hasVideo && !state.width && !state.height, "with no video and videoWidth 0");
    check(!(changes & ElementPlayer::FirstPicture), "and no first picture");
    check(!audio.hasScreen(), "it never has the screen");
    Present::VideoFrame frame;
    check(!hub.videoFrame(frame), "so its pictures never reach it");
    changes = video.poll(now += 0.1);
    check(video.hasScreen() && !video.state().paused && !(changes & ElementPlayer::PausedItself), "the video keeps the screen and plays on");
    check(!count(videoRecord, "vod destroyed"), "with its backend, and the decoder, still there");
}

// HTMLMediaElement around the rule, cut down to what decides a start: the paused flag, the load
// algorithm pausing it, a gesture play or load unlocking it, autoplay once there's enough data,
// play() rejecting with NotAllowedError, and the check WebKit makes again while one plays, each
// asking StartRule, over an ElementRouter.
struct Element {
    explicit Element(ElementRouter& player)
        : player(player)
    {
    }

    ElementRouter& player;
    bool autoplay { false };
    bool mediaDocument { false };
    // The page is handling a touch or a button press.
    bool gesture { false };
    bool unlocked { false };
    bool paused { true };
    std::vector<std::string> events;

    bool allowed()
    {
        StartRule::Ask ask;
        ask.paused = paused;
        ask.gesture = gesture;
        ask.unlocked = unlocked;
        ask.mediaDocument = mediaDocument;
        if (paused && gesture)
            unlocked = true;
        return StartRule::mayPlay(ask);
    }

    void start()
    {
        paused = false;
        events.push_back("play");
        player.play();
    }

    // What the promise settles with, before the element plays.
    std::string play()
    {
        if (!allowed())
            return "NotAllowedError";
        if (paused)
            start();
        return "ok";
    }

    // The app's play or pause for the element, Tab::mediaCommand, each under a gesture of its own.
    std::string command(bool play)
    {
        gesture = true;
        std::string result = "ok";
        if (play)
            result = this->play();
        else if (!paused) {
            paused = true;
            events.push_back("pause");
            player.pause();
        }
        gesture = false;
        return result;
    }

    // load(), and a new src or source, which runs the same algorithm.
    void load(const std::string& url)
    {
        reset();
        player.load(url);
    }

    // A MediaSource attach: the same algorithm, then samples the page pushes.
    SampleSink* attach(const std::string& url)
    {
        reset();
        return player.loadSamples(url);
    }

    void reset()
    {
        if (gesture)
            unlocked = true;
        if (!paused) {
            paused = true;
            events.push_back("pause");
        }
    }

    void poll(double now)
    {
        player.poll(now);
        if (autoplay && paused && player.state().ready == Ready::HaveEnoughData && allowed())
            start();
        else if (!paused && !allowed()) {
            paused = true;
            events.push_back("pause");
            player.pause();
        }
    }

    void settle(double& now)
    {
        for (int turn = 0; turn < 50; ++turn) {
            poll(now += 0.1);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }
};

void startRule()
{
    printf("a gesture behind every start\n");
    auto ways = [](bool video, bool gesture) {
        FakeBackend::Record record;
        record.fileDuration = 30;
        record.picture = true;
        ElementHub hub;
        ElementRouter player(fakeRouter(record), video, hub);
        if (video)
            player.takeScreen();
        double now = 0;
        const char* kind = video ? "<video>" : "<audio>";
        const char* with = gesture ? "after a gesture played it" : "with no gesture yet";
        char what[200];
        auto say = [&](const char* how) {
            snprintf(what, sizeof(what), "%s %s: %s", kind, with, how);
            return what;
        };

        Element autoplayed(player);
        autoplayed.autoplay = true;
        autoplayed.load(kClip);
        autoplayed.settle(now);
        check(autoplayed.paused && autoplayed.events.empty() && !count(record, "vod play"), say("autoplay, muted or not, never starts, no event"));

        Element element(player);
        element.load(kClip);
        element.settle(now);
        element.gesture = gesture;
        std::string settled = element.play();
        element.gesture = false;
        element.settle(now);
        if (gesture)
            check(settled == "ok" && !element.paused && count(record, "vod play") == 1, say("play() under it plays and keeps playing through the checks after"));
        else
            check(settled == "NotAllowedError" && element.paused && element.events.empty() && !count(record, "vod play"), say("play() rejects with NotAllowedError, stays paused, no event"));

        size_t plays = count(record, "vod play");
        element.load(kClip + "?again");
        element.settle(now);
        check(element.paused && element.play() == (gesture ? "ok" : "NotAllowedError"), say(gesture ? "a load after a play, then play() from a script, plays" : "a load, then play(), rejects"));
        element.load(kClip + "?pause");
        element.settle(now);
        element.autoplay = true;
        element.load(kClip + "?swap");
        element.settle(now);
        check(gesture ? !element.paused : element.paused && count(record, "vod play") == plays, say(gesture ? "a new source with autoplay starts" : "a new source with autoplay stays paused"));
        plays = count(record, "vod play");
        element.attach("blob:https://page.example/media-source?autoplay");
        element.settle(now);
        check(count(record, "vod load blob:https://page.example/media-source?autoplay pushed") == 1
                && (gesture ? !element.paused : element.paused && count(record, "vod play") == plays),
            say(gesture ? "a MediaSource attach with autoplay starts" : "a MediaSource attach with autoplay stays paused"));
        element.autoplay = false;
        element.attach("blob:https://page.example/media-source");
        element.settle(now);
        check(element.paused && element.play() == (gesture ? "ok" : "NotAllowedError"), say(gesture ? "a MediaSource attach plays on play()" : "a MediaSource attach rejects play()"));

        Element loaded(player);
        loaded.gesture = true;
        loaded.load(kClip);
        loaded.gesture = false;
        loaded.settle(now);
        check(loaded.paused && loaded.play() == "ok" && !loaded.paused, say("a load under a gesture unlocks another element for a later play()"));
    };
    for (bool video : { true, false }) {
        ways(video, false);
        ways(video, true);
    }

    // The app's command is the first play an element gets, with no gesture on the page before it.
    for (bool video : { true, false }) {
        FakeBackend::Record record;
        record.fileDuration = 30;
        record.picture = true;
        ElementHub hub;
        ElementRouter player(fakeRouter(record), video, hub);
        if (video)
            player.takeScreen();
        double now = 0;
        Element element(player);
        Element untouched(player);
        element.load(kClip);
        untouched.load(kClip + "?other");
        element.settle(now);
        untouched.settle(now);
        const char* kind = video ? "<video>" : "<audio>";
        char what[160];
        auto say = [&](const char* how) {
            snprintf(what, sizeof(what), "%s, first play from the app's command: %s", kind, how);
            return what;
        };
        check(element.command(true) == "ok" && !element.paused, say("it plays"));
        element.settle(now);
        check(!element.paused && count(record, "vod play") == 1, say("and keeps playing through the checks after"));
        element.command(false);
        element.settle(now);
        check(element.paused && element.play() == "ok" && !element.paused, say("after the app's pause, play() from a script plays"));
        check(untouched.paused && untouched.events.empty() && untouched.play() == "NotAllowedError", say("an element it never named stays locked"));
    }

    FakeBackend::Record record;
    record.fileDuration = 30;
    ElementHub hub;
    ElementRouter player(fakeRouter(record), true, hub);
    player.takeScreen();
    Element document(player);
    document.autoplay = true;
    document.mediaDocument = true;
    double now = 0;
    document.load(kClip);
    document.settle(now);
    check(!document.paused, "a file opened on its own plays");
}

// The engine's handover over two <video> elements, cut down to what decides a take. EnginePlayer is
// MediaPlayerPrivateWiiU's play(), yieldScreen(), screenTaken() and update() over an ElementRouter,
// update() making the element's callbacks in the same order, with callOnMainThread as a queue run
// after the timers each tick: on the console each hand-off came 150 to 200 ms after the one before,
// so the new owner's 100 ms timer had polled its load by the time the other heard it was parked. PageVideo is HTMLMediaElement's play state: the paused flag, readyState
// and the highest it reached, potentiallyPlaying(), updatePlayState() at each ready change, and
// mediaPlayerPlaybackStateChanged(), which pauses it only when the player and potentiallyPlaying()
// disagree. The rule is the engine's own ScreenOwner.
struct PageVideo;

bool pageGesture = false;

struct EnginePlayer {
    EnginePlayer(FakeBackend::Record& record, ElementHub& hub, ScreenOwner<EnginePlayer>& screen,
        std::vector<EnginePlayer*>& mainThread, std::vector<std::string>& log)
        : router(fakeRouter(record), true, hub, [&log](const std::string& line) { log.push_back(line); })
        , screen(screen)
        , mainThread(mainThread)
    {
    }

    ElementRouter router;
    ScreenOwner<EnginePlayer>& screen;
    std::vector<EnginePlayer*>& mainThread;
    PageVideo* element { nullptr };
    // What the engine did before ScreenOwner: every play() took the screen.
    bool everyPlayTakes { false };
    bool playRefused { false };
    double now { 0 };

    bool paused() const { return router.state().paused; }
    void yieldScreen()
    {
        router.park();
        mainThread.push_back(this);
    }
    void screenTaken() { router.takeScreen(); }

    void load(const std::string& url)
    {
        screen.take(*this, ScreenOwner<EnginePlayer>::Ask::Load, now);
        router.load(url);
    }

    void play()
    {
        using Ask = ScreenOwner<EnginePlayer>::Ask;
        if (!screen.take(*this, pageGesture || everyPlayTakes ? Ask::GesturePlay : Ask::Play, now)) {
            playRefused = true;
            mainThread.push_back(this);
            return;
        }
        router.play();
    }

    void pause() { router.pause(); }
    void update();
};

struct PageVideo {
    explicit PageVideo(EnginePlayer& player)
        : player(player)
    {
        player.element = this;
    }

    EnginePlayer& player;
    bool paused { true };
    Ready ready { Ready::HaveNothing };
    Ready readyMaximum { Ready::HaveNothing };

    bool potentiallyPlaying() const
    {
        if (paused)
            return false;
        return ready >= Ready::HaveFutureData || readyMaximum >= Ready::HaveFutureData;
    }

    void updatePlayState()
    {
        bool shouldBePlaying = potentiallyPlaying();
        if (shouldBePlaying && player.paused())
            player.play();
        else if (!shouldBePlaying && !player.paused())
            player.pause();
    }

    void readyStateChanged()
    {
        Ready next = player.router.state().ready;
        if (next == ready)
            return;
        ready = next;
        readyMaximum = std::max(readyMaximum, ready);
        updatePlayState();
    }

    void playbackStateChanged()
    {
        bool playerPaused = player.paused();
        if (playerPaused == !potentiallyPlaying())
            return;
        paused = playerPaused;
        updatePlayState();
    }

    // The app's controls: play() under a gesture, and pause().
    void tapPlay()
    {
        pageGesture = true;
        paused = false;
        updatePlayState();
        pageGesture = false;
    }

    void tapPause()
    {
        paused = true;
        updatePlayState();
    }
};

void EnginePlayer::update()
{
    unsigned changes = router.poll(now);
    if (!element)
        return;
    if (changes & ElementPlayer::ReadyChanged)
        element->readyStateChanged();
    if ((changes & ElementPlayer::PausedItself) || std::exchange(playRefused, false))
        element->playbackStateChanged();
}

// Play the first, pause it, play the second, play the first again, with each load taking longer
// than a tick from there on, as the console's did. Returns the hand-offs in the 10 s after the last
// tap.
struct PingPong {
    size_t handOffs { 0 };
    size_t holds { 0 };
    bool firstPlays { false };
    bool secondPaused { false };
    bool firstHasScreen { false };
    size_t firstReloadsWhereItWas { 0 };
};

PingPong pingPong(bool everyPlayTakes)
{
    FakeBackend::Record trailer;
    trailer.fileDuration = 52;
    trailer.picture = true;
    FakeBackend::Record m4a;
    m4a.fileDuration = 30;
    ElementHub hub;
    std::vector<std::string> log;
    ScreenOwner<EnginePlayer> screen([&log](const std::string& line) { log.push_back(line); });
    std::vector<EnginePlayer*> mainThread;
    EnginePlayer first(trailer, hub, screen, mainThread, log);
    EnginePlayer second(m4a, hub, screen, mainThread, log);
    first.everyPlayTakes = second.everyPlayTakes = everyPlayTakes;
    PageVideo firstVideo(first);
    PageVideo secondVideo(second);
    double now = 0;
    auto tick = [&] {
        now += 0.1;
        first.now = second.now = now;
        first.update();
        second.update();
        auto queued = std::move(mainThread);
        mainThread.clear();
        for (auto* player : queued)
            player->update();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    };
    auto ticks = [&](int count) {
        for (int turn = 0; turn < count; ++turn)
            tick();
    };

    first.load(kClip);
    second.load(kClip + "?m4a");
    ticks(10);
    firstVideo.tapPlay();
    ticks(20);
    first.router.seek(38.4);
    ticks(2);
    firstVideo.tapPause();
    ticks(5);
    double left = first.router.currentTime(now);
    m4a.holdLoads = true;
    secondVideo.tapPlay();
    ticks(25);
    trailer.holdLoads = true;
    log.clear();
    firstVideo.tapPlay();
    ticks(100);

    PingPong result;
    for (auto& line : log) {
        result.handOffs += line.rfind("a video took the screen", 0) == 0;
        result.holds += line.rfind("the screen went back and forth", 0) == 0;
    }
    result.firstPlays = !firstVideo.paused && !first.paused();
    result.secondPaused = secondVideo.paused && second.paused();
    result.firstHasScreen = screen.current() == &first;
    char load[64];
    snprintf(load, sizeof(load), " %g probed", left);
    result.firstReloadsWhereItWas = count(trailer, "vod load " + kClip + load);
    trailer.holdLoads = m4a.holdLoads = false;
    return result;
}

void handover()
{
    printf("two videos and the screen\n");
    PingPong fixed = pingPong(false);
    char what[160];
    snprintf(what, sizeof(what), "play, pause, play the other, play the first again: %zu hand-off in 10 s", fixed.handOffs);
    check(fixed.handOffs == 1 && !fixed.holds, what);
    check(fixed.firstPlays && fixed.firstHasScreen, "the first plays with the screen");
    check(fixed.secondPaused, "the second's element hears it paused");
    check(fixed.firstReloadsWhereItWas == 1, "the first loads again where it was paused");

    PingPong before = pingPong(true);
    snprintf(what, sizeof(what), "with every play() taking it, the guard holds it after %zu hand-offs, one line", before.handOffs);
    check(before.handOffs == ScreenOwner<EnginePlayer>::kMostPerSecond && before.holds == 1, what);
}

// An app's factory: none, one that gives null, and one that gives a player.
void factories()
{
    printf("element players from an app's factory\n");
    using Factory = std::function<std::unique_ptr<ElementPlayer>(bool)>;
    FakeBackend::Record record;
    ElementHub hub;
    std::unique_ptr<ElementPlayer> player;
    check(!makePlayer(player, Factory(), true) && !player, "no factory, no player");
    unsigned calls = 0;
    Factory none = [&calls](bool) -> std::unique_ptr<ElementPlayer> {
        ++calls;
        return nullptr;
    };
    check(!makePlayer(player, none, true) && !player && calls == 1, "a factory that gives null fails the load");
    Factory real = [&](bool video) -> std::unique_ptr<ElementPlayer> {
        ++calls;
        return std::make_unique<ElementRouter>(fakeRouter(record), video, hub);
    };
    check(makePlayer(player, real, true) && player && calls == 2, "a factory that gives one fills it");
    ElementPlayer* made = player.get();
    check(makePlayer(player, real, true) && player.get() == made && calls == 2, "a second load keeps it");
}

// The guard on its own: two players that read paused asking in turn every 150 ms, as on the console.
struct StubPlayer {
    bool paused() const { return true; }
    void yieldScreen() { }
    void screenTaken() { }
};

void guard()
{
    printf("the hand-off guard\n");
    using Ask = ScreenOwner<StubPlayer>::Ask;
    std::vector<std::string> log;
    ScreenOwner<StubPlayer> screen([&log](const std::string& line) { log.push_back(line); });
    StubPlayer a;
    StubPlayer b;
    check(screen.take(a, Ask::Load, 0) && !screen.take(b, Ask::Load, 0.1), "a load takes it from nobody, and waits behind one");
    double now = 0.1;
    unsigned given = 0;
    for (int turn = 0; turn < 20; ++turn) {
        now += 0.15;
        StubPlayer* before = screen.current();
        screen.take(turn % 2 ? a : b, Ask::Play, now);
        given += screen.current() != before;
    }
    check(given == ScreenOwner<StubPlayer>::kMostPerSecond && screen.held(), "four hand-offs, then it holds");
    check(log.size() == 1 && log[0] == "the screen went back and forth 5 times in a second between two videos, holding it", "with one line");
    StubPlayer* holder = screen.current();
    StubPlayer& other = holder == &a ? b : a;
    check(!screen.take(other, Ask::Play, now + 0.5), "a play() with no gesture waits");
    check(screen.take(other, Ask::GesturePlay, now + 2) && !screen.held(), "one after a quiet second gets it");
    check(screen.take(*holder, Ask::GesturePlay, now + 2.5), "and gestures after that change hands again");
    screen.release(*holder);
    check(!screen.current() && screen.take(other, Ask::Load, now + 3), "once it's gone, a load gets it");

    // A script asking every 150 ms while it holds doesn't keep a gesture out past a second.
    ScreenOwner<StubPlayer> busy([](const std::string&) { });
    now = 0;
    double latch = -1;
    busy.take(a, Ask::Play, now);
    for (int turn = 0; latch < 0 && turn < 20; ++turn) {
        now += 0.15;
        busy.take(turn % 2 ? a : b, Ask::Play, now);
        if (busy.held())
            latch = now;
    }
    check(latch >= 0, "a busy pair latches");
    StubPlayer& waiting = busy.current() == &a ? b : a;
    for (now = latch + 0.15; now < latch + 1.05; now += 0.15) {
        if (now >= latch + 0.5 && now < latch + 0.65)
            check(!busy.take(waiting, Ask::GesturePlay, now), "a gesture half a second after the latch waits");
        else
            busy.take(waiting, Ask::Play, now);
    }
    check(busy.take(waiting, Ask::GesturePlay, latch + 1.1) && !busy.held(), "one 1.1 s after the latch gets it, asks or not");

    // WEBKIT_SCREEN_GUARD=0.
    ScreenOwner<StubPlayer> open([&log](const std::string& line) { log.push_back(line); });
    open.setGuard(false);
    log.clear();
    now = 0;
    given = 0;
    open.take(a, Ask::Play, now);
    for (int turn = 0; turn < 20; ++turn) {
        now += 0.15;
        StubPlayer* before = open.current();
        open.take(turn % 2 ? a : b, Ask::Play, now);
        given += open.current() != before;
    }
    check(given == 20 && !open.held() && log.empty(), "with the guard off every hand-off goes through, with no line");
}

} // namespace

void hq()
{
    printf("the HQ button\n");
    auto variant = [](unsigned bandwidth, unsigned height) {
        Biscotti::Player::Quality quality;
        quality.bandwidth = bandwidth;
        quality.height = height;
        return quality;
    };
    {
        FakeBackend::Record record;
        record.fileDuration = 30;
        ElementHub hub;
        ElementRouter player(fakeRouter(record), true, hub);
        double now = 0;
        player.takeScreen();
        player.load(kClip);
        settle(player, now);
        check(!player.hasHigherQuality() && !player.stepQualityUp(), "a single file has nothing above it");
        check(count(record, "vod quality 1") == 0, "and the step asks the Router for nothing");
    }
    FakeBackend::Record record;
    record.fileDuration = 30;
    record.qualities = { variant(800000, 360), variant(1500000, 480), variant(3000000, 720) };
    ElementHub hub;
    ElementRouter player(fakeRouter(record), true, hub);
    double now = 0;
    player.takeScreen();
    player.load(kClip);
    settle(player, now);
    check(player.hasHigherQuality(), "a stream with variants has a higher one");
    check(player.stepQualityUp() && count(record, "vod quality 1") == 1, "the step asks for the next one up");
    check(player.stepQualityUp() && count(record, "vod quality 2") == 1, "and again for the top");
    check(!player.hasHigherQuality() && !player.stepQualityUp(), "then there's nothing above it");
    settle(player, now);
    check(!player.hasHigherQuality(), "which the next poll agrees with");

    // A menu's pick: the list as the playlist has it, a variant to stay on, then Auto.
    auto list = player.qualities();
    check(list.variants.size() == 3 && list.variants[2].height == 720 && list.variants[0].bandwidth == 800000, "the menu gets the variants in order");
    check(player.setQuality(0) && count(record, "vod quality 0") == 1, "a pick asks for that variant");
    check(player.qualities().playing == 0 && !player.qualities().automatic && player.hasHigherQuality(), "which plays, by hand, with ones above it");
    settle(player, now);
    check(!player.qualities().automatic, "and the next poll agrees");
    check(player.setQuality(-1) && count(record, "vod quality -1") == 1 && player.qualities().automatic, "Auto hands the pick back");
    check(!player.setQuality(3), "a pick past the end asks for nothing");

    FakeBackend::Record single;
    single.fileDuration = 30;
    ElementHub singleHub;
    ElementRouter file(fakeRouter(single), true, singleHub);
    file.takeScreen();
    file.load(kClip);
    settle(file, now);
    check(file.qualities().variants.empty() && !file.setQuality(-1), "a single file has no list and no pick");
}

void audioTracks()
{
    std::printf("audio tracks\n");
    FakeBackend::Record record;
    record.fileDuration = 30;
    record.tracks = { { TrackType::Audio, 4, "English", "en", true }, { TrackType::Audio, 7, "Commentary", "en", false },
        { TrackType::Text, 0, "Subs", "en", false }, { TrackType::Audio, 9, "", "fr", false } };
    ElementHub hub;
    ElementRouter player(fakeRouter(record), true, hub);
    double now = 0;
    player.takeScreen();
    player.load(kClip);
    settle(player, now);
    auto list = player.audioTracks();
    check(list.tracks.size() == 3 && list.tracks[1].label == "Commentary" && list.tracks[2].language == "fr", "the list has the audio tracks only, in order");
    check(list.playing == 0, "with the one playing");
    check(player.setAudioTrack(2) && count(record, "vod track audio 9") == 1, "a pick asks for that track by the backend's id");
    check(player.audioTracks().playing == 2, "which plays");
    settle(player, now);
    check(player.audioTracks().playing == 2, "and the next poll agrees");
    check(!player.setAudioTrack(3) && !player.setAudioTrack(-1), "a pick past either end asks for nothing");

    FakeBackend::Record single;
    single.fileDuration = 30;
    single.tracks = { { TrackType::Audio, 0, "Main", "en", true } };
    ElementHub singleHub;
    ElementRouter file(fakeRouter(single), true, singleHub);
    file.takeScreen();
    file.load(kClip);
    settle(file, now);
    check(file.audioTracks().tracks.empty() && !file.setAudioTrack(0), "one track has no list and no pick");
}

// A stream that is over leaves no variants or audio tracks behind, in the gap before the next
// poll reads the new one, and a pick the backend turns down isn't reported as taken.
void staleLists()
{
    std::printf("stale lists\n");
    auto variant = [](unsigned bandwidth, unsigned height) {
        Biscotti::Player::Quality quality;
        quality.bandwidth = bandwidth;
        quality.height = height;
        return quality;
    };
    FakeBackend::Record record;
    record.fileDuration = 30;
    record.qualities = { variant(800000, 360), variant(1500000, 480) };
    record.tracks = { { TrackType::Audio, 4, "English", "en", true }, { TrackType::Audio, 9, "", "fr", false } };
    record.textTracks = { { 0, TextTrack::Format::Text, true, "CC1", "" } };
    record.cues.resize(1);
    ElementHub hub;
    ElementRouter player(fakeRouter(record), true, hub);
    double now = 0;
    player.takeScreen();
    player.load(kClip);
    unsigned changes = settle(player, now);
    check((changes & ElementPlayer::TextCuesReady) && player.textTracks() == record.textTracks, "the first load has a track and a cue");
    check(player.qualities().variants.size() == 2 && player.audioTracks().tracks.size() == 2, "the stream's lists show while it plays");

    player.cancel();
    check(player.textTracks().empty() && player.takeTextCues().empty(), "cancel drops the text tracks and unread cues");
    check(player.qualities().variants.empty() && player.audioTracks().tracks.empty(), "a cancel leaves no lists");
    check(!player.hasHigherQuality() && !player.setQuality(0) && !player.setAudioTrack(1), "and nothing to pick");

    record.cues.resize(1);
    player.load(kClip);
    changes = settle(player, now);
    check((changes & ElementPlayer::TextTracksChanged) && (changes & ElementPlayer::TextCuesReady), "the same track and a new cue are reported");
    check(player.qualities().variants.size() == 2 && player.audioTracks().tracks.size() == 2, "the next load reads them again");
    record.qualities.clear();
    record.tracks.clear();
    player.load("http://example.test/other.mp4");
    check(player.textTracks().empty() && player.takeTextCues().empty(), "a new load drops the text tracks and unread cues before a poll");
    check(player.qualities().variants.empty() && player.audioTracks().tracks.empty() && !player.hasHigherQuality(), "a new load starts with none, before its first poll");
    check((settle(player, now) & ElementPlayer::TextTracksChanged) && player.textTracks() == record.textTracks,
        "a new source with the same list reports it again");

    FakeBackend::Record refusing;
    refusing.fileDuration = 30;
    refusing.qualities = { variant(800000, 360), variant(1500000, 480) };
    refusing.refuseQuality = true;
    ElementHub refusingHub;
    ElementRouter refused(fakeRouter(refusing), true, refusingHub);
    refused.takeScreen();
    refused.load(kClip);
    settle(refused, now);
    check(!refused.setQuality(1) && !refused.qualities().variants.empty() && refused.qualities().playing == 0, "a pick the backend turns down is false and changes nothing");
    check(!refused.setQuality(-1), "and so is handing the choice back");
}

// What a poll costs once nothing is changing: the allocations a poll makes with a few audio tracks and
// variants, which are the strings the backend's lists carry. A poll that finds the same lists keeps
// what it has instead of building the element's vectors again. Then the line a window of polls says.
void pollCost()
{
    std::printf("poll cost\n");
    auto variant = [](unsigned bandwidth, unsigned height) {
        Biscotti::Player::Quality quality;
        quality.name = std::to_string(height) + "p, a name long enough to need a block of its own";
        quality.bandwidth = bandwidth;
        quality.height = height;
        quality.width = height * 16 / 9;
        return quality;
    };
    FakeBackend::Record record;
    record.fileDuration = 30;
    record.qualities = { variant(800000, 360), variant(1500000, 480), variant(3000000, 720) };
    record.tracks = { { TrackType::Audio, 4, "English, the original mix of the film", "en", true },
        { TrackType::Audio, 7, "Commentary by the director and the crew", "en", false },
        { TrackType::Audio, 9, "Francais, doublage de la version cinema", "fr", false } };
    std::vector<std::string> lines;
    ElementHub hub;
    ElementRouter player(fakeRouter(record), true, hub, [&lines](const std::string& line) { lines.push_back(line); });
    double now = 0;
    player.takeScreen();
    player.load(kClip);
    settle(player, now);
    check(player.audioTracks().tracks.size() == 3 && player.qualities().variants.size() == 3, "the lists are in");

    // The fake backend's own copies are in every count, so the check is against the number a poll made
    // when it rebuilt the vectors each time, which was 21 with these lists.
    unsigned most = 0;
    for (int turn = 0; turn < 5; ++turn) {
        allocations = 0;
        countingAllocations = true;
        now += 0.1;
        player.poll(now);
        countingAllocations = false;
        most = std::max(most, allocations.load());
    }
    std::printf("  a settled poll made at most %u allocations\n", most);
    check(most <= 16, "a settled poll doesn't build the track and variant vectors again");

    // The pick still reads back from the backend at the next poll.
    check(player.setAudioTrack(1), "a pick goes through");
    now += 0.1;
    player.poll(now);
    check(player.audioTracks().playing == 1, "and the poll after it agrees");

    // The window's line: nothing for the first ten seconds, then one, with the counts of the polls in it.
    lines.clear();
    ElementHub window;
    ElementRouter second(fakeRouter(record), true, window, [&lines](const std::string& line) { lines.push_back(line); });
    double clock = 100;
    second.takeScreen();
    second.load(kClip);
    for (int turn = 0; turn < 99; ++turn) {
        clock += 0.1;
        second.poll(clock);
    }
    size_t polled = 0;
    for (auto& line : lines)
        polled += line.find("element polls:") == 0;
    check(polled == 0, "no line before ten seconds");
    for (int turn = 0; turn < 3; ++turn) {
        clock += 0.1;
        second.poll(clock);
    }
    std::string said;
    for (auto& line : lines) {
        if (line.find("element polls:") == 0)
            said = line;
    }
    std::printf("  %s\n", said.c_str());
    check(!said.empty() && said.find("across 1 players") != std::string::npos && said.find(" a second)") != std::string::npos,
        "then a line with the rate and the number of players");
    check(window.pollDone(clock + 0.1, 5, false).empty(), "and the window starts over");
}

int main()
{
    homePause();
    pollCost();
    staleLists();
    hq();
    audioTracks();
    videoLoad();
    rates();
    rateZero();
    seeks();
    errors();
    oneScreen();
    audioLimit();
    pushedLoads();
    audioOverVideo();
    startRule();
    handover();
    guard();
    factories();
    if (failures) {
        printf("%d failed\n", failures);
        return 1;
    }
    printf("all passed\n");
    return 0;
}
