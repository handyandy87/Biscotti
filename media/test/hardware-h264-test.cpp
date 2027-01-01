// Mac checks for HardwareH264 on the fake decoder, which counts every call the console would have
// stopped the app for. Each player below decodes on a thread of its own the way a backend does,
// and the checks read what it got and when. DecodeStats, the lease's log line, gets checked on
// made-up times.
//   hardware-h264-test

#include "DecodePhase.h"
#include "DecoderWatch.h"
#include "FakeDecoder.h"
#include "HardwareH264.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace Media;
using namespace std::chrono_literals;

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

constexpr int kBuffers = 4;
constexpr int kKeyframeEvery = 30;
const std::vector<uint8_t> kKeyframe = { 0, 0, 0, 1, 0x65, 0x88, 0x84, 0x00 };
const std::vector<uint8_t> kDelta = { 0, 0, 0, 1, 0x41, 0x9a, 0x00, 0x00 };

// A holder that only keeps count, for the checks that drive the lease by hand.
class Idle final : public HardwareH264::Holder {
public:
    void stopDecoding() override { ++stops; }
    void setUpAgain() override { ++backs; }

    unsigned stops = 0;
    unsigned backs = 0;
};

// A backend's decoding, cut down: set up at its size, decode into free textures, take the pictures
// back out, stop and clean up when told, set up again when told or when a decode is turned down.
// With restartEvery it flushes, cleans up and sets up again every that many units, the way an ad's
// new SPS does.
class Player final : public HardwareH264::Holder {
public:
    Player(int width, int height, unsigned restartEvery = 0)
        : m_width(width)
        , m_height(height)
        , m_restartEvery(restartEvery)
    {
    }
    ~Player() { unload(); }

    bool load(std::chrono::milliseconds wait = 0ms)
    {
        auto lease = HardwareH264::shared().take(*this, wait);
        if (!lease)
            return false;
        {
            std::lock_guard<std::mutex> locker(m_lock);
            m_lease = std::move(lease);
            m_quit = false;
            m_stopped = false;
        }
        m_thread = std::thread([this] { loop(); });
        return true;
    }

    void unload()
    {
        {
            std::lock_guard<std::mutex> locker(m_lock);
            m_quit = true;
            m_changed.notify_all();
        }
        if (m_thread.joinable())
            m_thread.join();
        m_lease.reset();
    }

    void stopDecoding() override
    {
        std::lock_guard<std::mutex> locker(m_lock);
        ++m_stops;
        m_stopped = true;
        m_changed.notify_all();
    }

    void setUpAgain() override
    {
        std::lock_guard<std::mutex> locker(m_lock);
        ++m_backs;
        m_stopped = false;
        m_changed.notify_all();
    }

    // Waits for count more pictures than there are now.
    bool waitPictures(unsigned count, std::chrono::milliseconds wait = 2000ms)
    {
        std::unique_lock<std::mutex> locker(m_lock);
        unsigned target = m_pictures + count;
        return m_changed.wait_for(locker, wait, [&] { return m_pictures >= target; });
    }

    unsigned pictures()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_pictures;
    }
    unsigned setups()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_setups;
    }
    unsigned refused()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_refused;
    }
    unsigned stops()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_stops;
    }
    unsigned backs()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_backs;
    }
    unsigned wrongSize()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_wrongSize;
    }

private:
    void loop()
    {
        std::vector<int> free;
        std::vector<int> out;
        bool open = false;
        unsigned unit = 0;
        std::unique_lock<std::mutex> locker(m_lock);
        while (!m_quit) {
            if (m_stopped) {
                if (open) {
                    locker.unlock();
                    m_lease->cleanup();
                    locker.lock();
                    open = false;
                }
                m_changed.wait(locker);
                continue;
            }
            if (!open) {
                locker.unlock();
                int result = m_lease->setup(m_width, m_height, kBuffers, HardwareH264::kMaxUnit);
                locker.lock();
                if (result) {
                    ++m_refused;
                    m_changed.wait_for(locker, 10ms);
                    continue;
                }
                open = true;
                unit = 0;
                free.clear();
                for (int index = 0; index < kBuffers; ++index)
                    free.push_back(index);
                ++m_setups;
            }
            if (free.empty()) {
                m_changed.wait_for(locker, 10ms);
                continue;
            }
            int index = free.back();
            free.pop_back();
            const auto& data = unit % kKeyframeEvery ? kDelta : kKeyframe;
            double time = unit++ / 60.0;
            locker.unlock();
            if (m_lease->decode(data.data(), data.size(), index, time) == WIIU_DECODER_NOT_NOW) {
                m_lease->cleanup();
                locker.lock();
                open = false;
                continue;
            }
            bool restart = m_restartEvery && unit % m_restartEvery == 0;
            if (restart)
                m_lease->flush();
            out.clear();
            int picture;
            double pictureTime;
            unsigned wrong = 0;
            while (m_lease->takeOutput(&picture, &pictureTime)) {
                yuv_texture_t* texture = m_lease->texture(picture);
                if (!texture || texture->yTex.surface.width != static_cast<uint32_t>(m_width))
                    ++wrong;
                out.push_back(picture);
            }
            if (restart)
                m_lease->cleanup();
            locker.lock();
            free.insert(free.end(), out.begin(), out.end());
            m_pictures += static_cast<unsigned>(out.size());
            m_wrongSize += wrong;
            m_changed.notify_all();
            if (restart)
                open = false;
        }
        if (open) {
            locker.unlock();
            m_lease->cleanup();
        }
    }

    const int m_width;
    const int m_height;
    const unsigned m_restartEvery;
    std::unique_ptr<HardwareH264::Lease> m_lease;
    std::thread m_thread;
    std::mutex m_lock;
    std::condition_variable m_changed;
    bool m_quit = false;
    bool m_stopped = false;
    unsigned m_pictures = 0;
    unsigned m_setups = 0;
    unsigned m_refused = 0;
    unsigned m_stops = 0;
    unsigned m_backs = 0;
    unsigned m_wrongSize = 0;
};

// The HOME button: ProcUI's release, the app away from the decoder for a while, then the acquire.
void home(std::chrono::milliseconds away = 100ms)
{
    HardwareH264::shared().foregroundReleased();
    FakeDecoder::setReachable(false);
    std::this_thread::sleep_for(away);
    FakeDecoder::setReachable(true);
    HardwareH264::shared().foregroundAcquired();
}

void leaseAndGiveBack()
{
    printf("lease, give back, take again at another size\n");
    auto& owner = HardwareH264::shared();
    check(owner.reserved(), "the block is set aside");
    unsigned setups = FakeDecoder::setups();
    {
        Player live(1280, 720);
        check(live.load(), "a player takes the lease");
        check(live.waitPictures(20), "and decodes");
        check(live.wrongSize() == 0, "into 1280-wide textures");
        live.unload();
        check(live.setups() == 1 && FakeDecoder::setups() == setups + 1, "one setup");
    }
    {
        Player source(1920, 1080);
        check(source.load(), "the lease comes back for another");
        check(source.waitPictures(20), "which decodes");
        check(source.wrongSize() == 0, "into 1920-wide textures");
    }
    {
        Idle idle;
        auto lease = owner.take(idle);
        check(lease != nullptr, "taken by hand");
        check(lease->setup(3840, 2160, kBuffers, HardwareH264::kMaxUnit) == -1, "2160p is refused, past the block");
        check(lease->setup(1280, 720, HardwareH264::kTextures + 1, HardwareH264::kMaxUnit) == -1,
            "and so are more textures than it holds");
        check(!lease->setUp(), "which leaves it not set up");
        check(lease->setup(1280, 720, kBuffers, HardwareH264::kMaxUnit) == 0, "720p sets up");
        check(lease->setup(960, 540, kBuffers, HardwareH264::kMaxUnit) == 0, "and again at 540p, with no cleanup between");
        check(lease->setup(720, 1280, kBuffers, HardwareH264::kMaxUnit) == 0, "a 720x1280 portrait picture sets up, fewer bytes than 1080p");
        check(lease->setup(1080, 1920, kBuffers, HardwareH264::kMaxUnit) == -1, "1080x1920 is refused, more bytes than 1080p");
        check(lease->setup(1920, 1080, kBuffers, HardwareH264::kMaxUnit) == 0, "1080p still sets up");
        check(lease->setUp(), "set up");
    }
    {
        Idle idle;
        auto lease = owner.take(idle);
        check(lease && lease->setup(1280, 720, kBuffers, HardwareH264::kMaxUnit) == 0,
            "a lease given back while set up got cleaned up");
    }
}

void releaseAndAcquire()
{
    printf("release and acquire mid-lease\n");
    Player live(1280, 720);
    check(live.load(), "a player takes the lease");
    check(live.waitPictures(20), "and decodes");
    HardwareH264::shared().foregroundReleased();
    FakeDecoder::setReachable(false);
    check(live.stops() == 1, "the release tells the holder to stop");
    check(!HardwareH264::shared().foreground(), "the owner knows it's away");
    unsigned pictures = live.pictures();
    std::this_thread::sleep_for(100ms);
    check(live.pictures() == pictures, "nothing decodes while away");
    FakeDecoder::setReachable(true);
    HardwareH264::shared().foregroundAcquired();
    check(live.backs() == 1, "the acquire tells it to set up again");
    check(live.waitPictures(20), "it decodes again");
    check(live.setups() == 2, "after a second setup");
    home();
    home(20ms);
    check(live.waitPictures(20) && live.stops() == 3 && live.backs() == 3, "twice more, back to back");
}

void releaseWithoutHolder()
{
    printf("release with no holder, and a lease taken while away\n");
    home();
    auto& owner = HardwareH264::shared();
    owner.foregroundReleased();
    FakeDecoder::setReachable(false);
    Player live(1280, 720);
    check(live.load(), "the lease can be taken while away");
    std::this_thread::sleep_for(60ms);
    check(live.setups() == 0 && live.refused() > 0, "but setup is refused");
    FakeDecoder::setReachable(true);
    owner.foregroundAcquired();
    check(live.waitPictures(20), "until the acquire");
}

void listener()
{
    printf("a listener on the same release and acquire\n");
    auto& owner = HardwareH264::shared();
    std::vector<std::string> heard;
    Idle holder;
    auto lease = owner.take(holder);
    unsigned stops = holder.stops;
    unsigned backs = holder.backs;
    owner.setForegroundListener(&heard, [&](bool foreground) {
        heard.push_back(std::string(foreground ? "acquire" : "release") + " after " + std::to_string(holder.stops - stops)
            + "/" + std::to_string(holder.backs - backs));
    });
    home();
    check(heard.size() == 2, "it hears each");
    check(heard.size() == 2 && heard[0] == "release after 0/0", "the release before the holder");
    check(heard.size() == 2 && heard[1] == "acquire after 1/1", "the acquire after it");
    unsigned other = 0;
    owner.setForegroundListener(&other, [&](bool) { ++other; });
    home();
    check(heard.size() == 4 && other == 2, "a second owner's hears them too");
    owner.setForegroundListener(&other, nullptr);
    home();
    check(heard.size() == 6 && other == 2, "taking one off leaves the other");
    owner.setForegroundListener(&heard, nullptr);
    home();
    check(heard.size() == 6, "nothing once it's taken off");
    lease.reset();
}

void secondTaker()
{
    printf("a second taker\n");
    auto& owner = HardwareH264::shared();
    Player live(1280, 720);
    check(live.load(), "the first takes the lease");
    Idle idle;
    check(owner.take(idle) == nullptr, "the second is refused");
    auto start = std::chrono::steady_clock::now();
    check(owner.take(idle, 50ms) == nullptr, "and again after waiting");
    check(std::chrono::steady_clock::now() - start >= 50ms, "for as long as it asked");
    std::unique_ptr<HardwareH264::Lease> lease;
    std::thread taker([&] { lease = owner.take(idle, 2000ms); });
    std::this_thread::sleep_for(50ms);
    live.unload();
    taker.join();
    check(lease != nullptr, "a waiting taker gets it once it's given back");
    home();
    check(idle.stops == 1 && idle.backs == 1, "and hears the release and acquire from then on");
    check(live.stops() == 0, "the one that gave it back doesn't");
}

void holderThatDoesntAnswer()
{
    printf("a holder that doesn't answer the release\n");
    auto& owner = HardwareH264::shared();
    Idle idle;
    auto lease = owner.take(idle);
    check(lease && lease->setup(1280, 720, kBuffers, HardwareH264::kMaxUnit) == 0, "set up");
    auto start = std::chrono::steady_clock::now();
    owner.foregroundReleased();
    FakeDecoder::setReachable(false);
    // Set up with no call in it, so the release ends the decoder itself once the holder's grace is up.
    auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
    char line[120];
    snprintf(line, sizeof(line), "the release ends the idle decoder itself and returns after %ld ms", static_cast<long>(waited.count()));
    check(waited < 600ms && !lease->setUp(), line);
    lease.reset();
    check(owner.take(idle) != nullptr, "the lease given back while away is free again");
    FakeDecoder::setReachable(true);
    owner.foregroundAcquired();
    lease = owner.take(idle);
    check(lease && lease->setup(1280, 720, kBuffers, HardwareH264::kMaxUnit) == 0,
        "the acquire ended the decoder, so the next setup works");
}

void foregroundDuringSetup()
{
    printf("the foreground while H264DEC opens\n");
    auto& owner = HardwareH264::shared();
    Idle idle;
    auto lease = owner.take(idle);
    FakeDecoder::setSetupTime(300ms);
    std::thread opener([&] { lease->setup(1280, 720, kBuffers, HardwareH264::kMaxUnit); });
    std::this_thread::sleep_for(50ms);
    auto start = std::chrono::steady_clock::now();
    bool foreground = owner.foreground();
    auto waited = std::chrono::steady_clock::now() - start;
    opener.join();
    FakeDecoder::setSetupTime(0ms);
    check(foreground && waited < 20ms, "asking doesn't wait out a setup");
    FakeDecoder::setSetupTime(300ms);
    opener = std::thread([&] { lease->cleanup(); });
    std::this_thread::sleep_for(50ms);
    start = std::chrono::steady_clock::now();
    foreground = owner.foreground();
    waited = std::chrono::steady_clock::now() - start;
    opener.join();
    FakeDecoder::setSetupTime(0ms);
    check(foreground && waited < 20ms, "or a cleanup");
}

void takerGivesUp()
{
    printf("a taker that gives up\n");
    auto& owner = HardwareH264::shared();
    Player live(1280, 720);
    check(live.load(), "one player has the lease");
    Idle idle;
    std::atomic<bool> unloading { false };
    std::unique_ptr<HardwareH264::Lease> lease;
    auto start = std::chrono::steady_clock::now();
    std::thread taker([&] { lease = owner.take(idle, 2000ms, [&] { return unloading.load(); }); });
    std::this_thread::sleep_for(50ms);
    unloading = true;
    taker.join();
    auto waited = std::chrono::steady_clock::now() - start;
    check(!lease && waited < 200ms, "the next load's wait ends as soon as it's unloaded, not after 2 s");
    start = std::chrono::steady_clock::now();
    lease = owner.take(idle, 50ms, [] { return false; });
    waited = std::chrono::steady_clock::now() - start;
    check(!lease && waited >= 45ms, "and one that doesn't give up still waits it out");
}

// A holder whose decode thread hung: it waits its own 2 s and never cleans up.
class Hung final : public HardwareH264::Holder {
public:
    void stopDecoding() override { std::this_thread::sleep_for(2000ms); }
    void setUpAgain() override { }
};

void hungHolder()
{
    printf("a holder whose decode thread hung\n");
    auto& owner = HardwareH264::shared();
    Hung hung;
    auto lease = owner.take(hung);
    check(lease && lease->setup(1280, 720, kBuffers, HardwareH264::kMaxUnit) == 0, "set up");
    auto start = std::chrono::steady_clock::now();
    owner.foregroundReleased();
    FakeDecoder::setReachable(false);
    auto waited = std::chrono::steady_clock::now() - start;
    check(waited >= 1900ms && waited < 2500ms, "the release waits 2 s in all, not the holder's 2 s and then its own");
    lease.reset();
    FakeDecoder::setReachable(true);
    owner.foregroundAcquired();
}

void liveVodLive()
{
    printf("live to VOD to live\n");
    unsigned setups = FakeDecoder::setups();
    auto live = std::make_unique<Player>(1280, 720);
    check(live->load(), "live takes the lease");
    check(live->waitPictures(20), "and decodes");

    // The router makes the next backend while the last one unloads on its own thread.
    auto vod = std::make_unique<Player>(1920, 1080);
    bool vodLoaded = false;
    std::thread loader([&] { vodLoaded = vod->load(2000ms); });
    std::this_thread::sleep_for(20ms);
    live.reset();
    loader.join();
    check(vodLoaded, "VOD gets it once live gives it back");
    check(vod->waitPictures(20) && vod->wrongSize() == 0, "and decodes at 1080p");
    home();
    check(vod->waitPictures(20) && vod->stops() == 1, "HOME during VOD, then back");

    live = std::make_unique<Player>(1280, 720);
    bool liveLoaded = false;
    loader = std::thread([&] { liveLoaded = live->load(2000ms); });
    std::this_thread::sleep_for(20ms);
    vod.reset();
    loader.join();
    check(liveLoaded, "live again once VOD gives it back");
    check(live->waitPictures(20) && live->wrongSize() == 0, "and decodes at 720p");
    live.reset();
    check(FakeDecoder::setups() == setups + 4, "four setups, all in the one block");
}

const int kCalls[] = { WIIU_DECODER_CALL_SETUP, WIIU_DECODER_CALL_SET_BITSTREAM, WIIU_DECODER_CALL_EXECUTE,
    WIIU_DECODER_CALL_FLUSH, WIIU_DECODER_CALL_END, WIIU_DECODER_CALL_CLOSE };

const char* callName(int call)
{
    switch (call) {
    case WIIU_DECODER_CALL_SETUP:
        return "setup";
    case WIIU_DECODER_CALL_SET_BITSTREAM:
        return "SetBitstream";
    case WIIU_DECODER_CALL_EXECUTE:
        return "Execute";
    case WIIU_DECODER_CALL_FLUSH:
        return "Flush";
    case WIIU_DECODER_CALL_END:
        return "End";
    default:
        return "Close";
    }
}

// HOME with a call of each kind in H264DEC, many times each, on a player that restarts every 10
// units. The call comes back 0 to 30 ms into the release, so the release has to wait for it and
// the cleanup, return well inside its 2 s with no call in flight, and the player has to decode again
// after the acquire.
void releaseAtEveryCall()
{
    printf("HOME during each call into H264DEC\n");
    auto& owner = HardwareH264::shared();
    constexpr int kRuns = 40;
    for (int call : kCalls) {
        Player player(1280, 720, 10);
        player.load();
        player.waitPictures(5);
        int held = 0, late = 0, flying = 0, dead = 0;
        long longest = 0;
        for (int run = 0; run < kRuns; ++run) {
            FakeDecoder::holdCalls(call);
            if (!FakeDecoder::waitForHeldCall(2000ms)) {
                FakeDecoder::letCallsGo();
                continue;
            }
            ++held;
            int inFlight = -1;
            auto start = std::chrono::steady_clock::now();
            std::thread release([&] {
                owner.foregroundReleased();
                inFlight = FakeDecoder::callsInFlight() + (owner.inCall() ? 1 : 0);
            });
            std::this_thread::sleep_for(std::chrono::milliseconds(run % 4 * 10));
            FakeDecoder::letCallsGo();
            release.join();
            long waited = static_cast<long>(
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
            longest = std::max(longest, waited);
            late += waited > 500;
            flying += inFlight != 0;
            FakeDecoder::setReachable(false);
            std::this_thread::sleep_for(5ms);
            FakeDecoder::setReachable(true);
            owner.foregroundAcquired();
            dead += !player.waitPictures(5);
        }
        char line[200];
        snprintf(line, sizeof(line),
            "%s: %d of %d held, %d past 500 ms (longest %ld ms), %d with a call in flight, %d that didn't decode again",
            callName(call), held, kRuns, late, longest, flying, dead);
        check(held == kRuns && !late && !flying && !dead, line);
    }
}

// HOME with a call of each kind that doesn't come back within the release's wait, 200 ms here. The
// release has to give up on time, End and Close must not run until the acquire, and the player has
// to decode again after it, whether the call comes back while away or only after the acquire.
void releaseWithCallStuck()
{
    printf("HOME during a call that doesn't come back\n");
    auto& owner = HardwareH264::shared();
    owner.setReleaseWait(200ms);
    constexpr int kRuns = 10;
    for (int call : kCalls) {
        Player player(1280, 720, 10);
        player.load();
        player.waitPictures(5);
        int held = 0, early = 0, late = 0, dead = 0;
        for (int run = 0; run < kRuns; ++run) {
            FakeDecoder::holdCalls(call);
            if (!FakeDecoder::waitForHeldCall(2000ms)) {
                FakeDecoder::letCallsGo();
                continue;
            }
            ++held;
            auto start = std::chrono::steady_clock::now();
            owner.foregroundReleased();
            auto waited = std::chrono::steady_clock::now() - start;
            early += !owner.inCall();
            late += waited > 400ms;
            FakeDecoder::setReachable(false);
            bool whileAway = run % 2 == 0;
            if (whileAway) {
                FakeDecoder::letCallsGo();
                std::this_thread::sleep_for(20ms);
            }
            FakeDecoder::setReachable(true);
            owner.foregroundAcquired();
            if (!whileAway)
                FakeDecoder::letCallsGo();
            dead += !player.waitPictures(5);
        }
        char line[200];
        snprintf(line, sizeof(line), "%s: %d of %d held, %d gave up with no call in flight, %d past 400 ms, %d that didn't decode again",
            callName(call), held, kRuns, early, late, dead);
        check(held == kRuns && !early && !late && !dead, line);
    }
    owner.setReleaseWait(2000ms);
}

// A flush still in flight when the release gives up comes back after the acquire. The decoder it
// ran on crossed HOME, so the lease's next cleanup ends it without a flush.
void cleanupAfterGiveUp()
{
    printf("cleanup of a decoder that crossed a release that gave up\n");
    auto& owner = HardwareH264::shared();
    owner.setReleaseWait(200ms);
    Idle idle;
    auto lease = owner.take(idle);
    check(lease && !lease->setup(1280, 720, 4, HardwareH264::kMaxUnit), "set up");
    unsigned failures = FakeDecoder::failures();
    FakeDecoder::holdCalls(WIIU_DECODER_CALL_FLUSH);
    std::thread flusher([&] { lease->flush(); });
    check(FakeDecoder::waitForHeldCall(2000ms), "the flush is held");
    owner.foregroundReleased();
    owner.foregroundAcquired();
    FakeDecoder::letCallsGo();
    flusher.join();
    unsigned flushes = FakeDecoder::cleanupFlushes();
    lease->cleanup();
    check(FakeDecoder::cleanupFlushes() == flushes, "the cleanup ends it without a flush");
    check(!lease->setUp() && FakeDecoder::failures() == failures, "and ends it");
    lease.reset();
    owner.setReleaseWait(2000ms);
}

} // namespace

// I B B P B B P in decode order through a decoder that holds one picture back, then one that
// puts them out as they go in.
void decodeStats()
{
    printf("DecodeStats\n");
    DecodeStats stats;
    H264::PictureKind i { true, true, true, 'I' };
    H264::PictureKind p { true, true, false, 'P' };
    H264::PictureKind b { true, false, false, 'B' };
    const double frame = 1.0 / 60;
    struct Unit {
        H264::PictureKind kind;
        int number;
        double call;
    };
    const Unit order[] = { { i, 0, 0.04 }, { p, 3, 0.02 }, { b, 1, 0.016 }, { b, 2, 0.018 }, { p, 6, 0.022 }, { b, 4, 0.016 }, { b, 5, 0.016 } };
    double now = 0;
    int held = -1;
    for (const Unit& unit : order) {
        now += unit.call;
        stats.decoded(unit.kind, unit.number * frame, unit.call, now);
        // A reference picture waits for the ones before it, and a B goes straight out.
        if (unit.kind.reference) {
            if (held >= 0)
                stats.out(held * frame, now);
            held = unit.number;
        } else
            stats.out(unit.number * frame, now);
    }
    std::string line;
    check(!stats.line(now, line), "no line before 5 s");
    check(stats.line(now + 5, line), "a line 5 s after the first unit");
    printf("  %s\n", line.c_str());
    check(line.find(" I 1 at 40.0 ms, 40.0 worst, 0 non-reference;") != std::string::npos, "keyframes counted and timed");
    check(line.find(" P 2 at 21.0 ms, 22.0 worst, 0 non-reference;") != std::string::npos, "P pictures counted and timed");
    check(line.find(" B 4 at 16.5 ms, 18.0 worst, 4 non-reference;") != std::string::npos, "B pictures counted and timed");
    // I0 out after P3 went in, P3 after B1, B2 and P6, the B-frames at once: 1 + 3 + 0 * 4 over 6.
    check(line.find(" out 0.7 units and ") != std::string::npos && line.find(", 3 and ") != std::string::npos,
        "units in before each picture came out");
    check(line.find(" 0 out of order, 0 never out") != std::string::npos, "all in order, P6 still held");
    check(!stats.line(now + 6, line), "counts start over after a line");

    stats.reset();
    now = 0;
    for (const Unit& unit : order) {
        now += unit.call;
        stats.decoded(unit.kind, unit.number * frame, unit.call, now);
        stats.out(unit.number * frame, now);
    }
    check(stats.line(now + 5, line), "a line after a reset");
    check(line.find(" out 0.0 units and 0.0 ms after going in on average, 0 and 0.0 at worst; 2 out of order, 0 never out")
            != std::string::npos,
        "a decoder that puts pictures out in decode order shows B-frames out of order");
    printf("  %s\n", line.c_str());

    stats.reset();
    for (int unit = 0; unit < 40; ++unit)
        stats.decoded(p, unit * frame, 0.02, unit * 0.02);
    check(stats.line(5, line) && line.find(" 8 never out") != std::string::npos, "units whose pictures never came out");
}

// The clock thread's watch on a call into the decoder, on made-up times.
void decoderWatchLogic()
{
    printf("a call that stops answering, on made-up times\n");
    using Act = DecoderWatch::Act;
    DecoderWatch watch;
    check(watch.look(false, true, 0, 5000, 2) == Act::Wait, "no call, nothing to say");
    check(watch.look(true, true, 1000, 2900, 2) == Act::Wait, "a call under the bound waits");
    check(watch.look(true, true, 1000, 3000, 2) == Act::Stuck, "a call at the bound is stuck");
    check(watch.look(true, true, 1000, 4000, 2) == Act::Wait, "and said once");
    check(watch.look(false, true, 0, 4100, 2) == Act::Back, "it's back when the call ends");
    check(watch.look(false, true, 0, 4200, 2) == Act::Wait, "and said once");
    check(watch.look(true, true, 5000, 7000, 2) == Act::Stuck, "the next call that sticks is said too");
    check(watch.look(true, true, 7100, 7200, 2) == Act::Back, "a new call under it means it came back");
    check(watch.look(true, false, 8000, 20000, 2) == Act::Wait, "no foreground, a call hangs by design");
    check(watch.look(true, true, 8000, 20000, 0) == Act::Wait, "a bound of 0 waits on");
    DecoderWatch wrapped;
    check(wrapped.look(true, true, 0xfffffff0u, 0x7d0u - 0x10, 2) == Act::Stuck, "the clock's wrap doesn't hide a call");
}

// A call that never answers, held in the fake decoder with the app in the foreground, is said to be
// stuck once at the bound, and said to be back when it comes back and decoding goes on.
void decoderCallStuck()
{
    printf("a decoder call that never answers\n");
    Player player(1280, 720, 10);
    player.load();
    player.waitPictures(5);
    auto& owner = HardwareH264::shared();
    for (int call : { WIIU_DECODER_CALL_EXECUTE, WIIU_DECODER_CALL_SET_BITSTREAM }) {
        FakeDecoder::holdCalls(call);
        bool held = FakeDecoder::waitForHeldCall(2000ms);
        check(held, "the call is held");
        DecoderWatch watch;
        using Act = DecoderWatch::Act;
        auto begin = std::chrono::steady_clock::now();
        int stuck = 0;
        long stuckAfter = -1;
        for (int pass = 0; pass < 100 && held; ++pass) {
            uint32_t started = 0;
            bool inCall = owner.callRunning(started);
            if (watch.look(inCall, owner.foreground(), started, DecodePhase::milliseconds(), 0.2) == Act::Stuck) {
                ++stuck;
                if (stuckAfter < 0)
                    stuckAfter = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin).count();
            }
            std::this_thread::sleep_for(10ms);
        }
        char line[160];
        snprintf(line, sizeof(line), "stuck once, %ld ms in, with the call held for a second", stuckAfter);
        check(stuck == 1 && stuckAfter >= 100 && stuckAfter < 500, line);
        FakeDecoder::letCallsGo();
        bool back = false;
        for (int pass = 0; pass < 100 && !back; ++pass) {
            uint32_t started = 0;
            bool inCall = owner.callRunning(started);
            back = watch.look(inCall, owner.foreground(), started, DecodePhase::milliseconds(), 0.2) == Act::Back;
            std::this_thread::sleep_for(5ms);
        }
        check(back, "back once the call is let go");
        check(player.waitPictures(5), "and decoding goes on");
    }
}

int main()
{
    decoderWatchLogic();
    decodeStats();
    leaseAndGiveBack();
    releaseAndAcquire();
    releaseWithoutHolder();
    listener();
    secondTaker();
    holderThatDoesntAnswer();
    foregroundDuringSetup();
    takerGivesUp();
    hungHolder();
    liveVodLive();
    releaseAtEveryCall();
    releaseWithCallStuck();
    cleanupAfterGiveUp();
    decoderCallStuck();
    check(FakeDecoder::failures() == 0, "the fake decoder saw nothing the console would stop the app for");
    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
