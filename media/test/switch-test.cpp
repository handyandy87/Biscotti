// StreamPlayer and FfmpegBackend in one process, taking turns with the decoder the way the Router
// switches them: live through StreamPlayer, a VOD through FfmpegBackend, then live again, with the
// HOME menu taken mid-lease in each. Both go through HardwareH264 and media/test/fakes' decoder,
// which counts every time the block gets set aside and fails any call the lease doesn't allow.
//
//   switch-test <live init.mp4> <live segment a> <live segment b> <vod init.mp4> <vod segment>
//
// The live segments are 2 s each, a then b, and the test writes a clip of them moved in time back
// to back, which ReplayFetcher plays as live. The VOD segment runs 10 s, and three of it moved the
// same way make a VOD playlist the backend reads through curl as file:// URLs.

#include "FakeDecoder.h"
#include "FfmpegBackend.h"
#include "HardwareH264.h"
#include "ReplayFetcher.h"
#include "audio/Voices.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace SwitchTest {

// In switch-test-live.cpp. screen gets the player's picture source.
std::unique_ptr<Biscotti::Player> makeLivePlayer(Media::Fetcher&, std::function<void(const std::string&)> log,
    Present::VideoSource*& screen);

} // namespace SwitchTest

namespace {

using Clock = std::chrono::steady_clock;
using State = Biscotti::Player::State;

int failures = 0;

void check(bool ok, const char* what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        ++failures;
    }
}

std::vector<uint8_t> readFile(const std::string& path)
{
    std::ifstream file(path, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

bool writeFile(const std::string& path, const std::string& text)
{
    std::ofstream file(path, std::ios::binary);
    file << text;
    return static_cast<bool>(file);
}

bool writeFile(const std::string& path, const std::vector<uint8_t>& bytes)
{
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(file);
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

// The timescale of every track in an init segment, by track id.
std::vector<std::pair<uint32_t, uint32_t>> timescales(const std::vector<uint8_t>& init)
{
    std::vector<std::pair<uint32_t, uint32_t>> found;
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
            found.emplace_back(track, timescale);
        });
    });
    return found;
}

// segment with every tfdt moved by seconds, 32-bit and 64-bit ones both.
bool shift(std::vector<uint8_t>& segment, double seconds, const std::vector<std::pair<uint32_t, uint32_t>>& scales)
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
                uint32_t timescale = 0;
                for (auto& scale : scales) {
                    if (scale.first == track)
                        timescale = scale.second;
                }
                if (!timescale) {
                    ok = false;
                    return;
                }
                int64_t moved = std::llround(seconds * timescale);
                if (data[body]) {
                    uint64_t time = (uint64_t(read32(data + body + 4)) << 32) | read32(data + body + 8);
                    time += moved;
                    write32(data + body + 4, static_cast<uint32_t>(time >> 32));
                    write32(data + body + 8, static_cast<uint32_t>(time));
                } else {
                    int64_t time = int64_t(read32(data + body + 4)) + moved;
                    if (time < 0 || time > int64_t(UINT32_MAX)) {
                        ok = false;
                        return;
                    }
                    write32(data + body + 4, static_cast<uint32_t>(time));
                }
            });
        });
    });
    return ok;
}

// A clip in folder: init.mp4, then count segments, each one of pieces in turn moved on by
// however long a round of pieces runs, and a playlist that has ended.
bool writeClip(const std::string& folder, const std::vector<uint8_t>& init, const std::vector<std::vector<uint8_t>>& pieces,
    double pieceSeconds, unsigned count)
{
    auto scales = timescales(init);
    if (!writeFile(folder + "/init.mp4", init))
        return false;
    char line[128];
    std::string playlist = "#EXTM3U\n#EXT-X-VERSION:6\n";
    snprintf(line, sizeof(line), "#EXT-X-TARGETDURATION:%.0f\n", std::ceil(pieceSeconds));
    playlist += line;
    playlist += "#EXT-X-PLAYLIST-TYPE:VOD\n#EXT-X-MEDIA-SEQUENCE:0\n#EXT-X-MAP:URI=\"init.mp4\"\n";
    for (unsigned index = 0; index < count; ++index) {
        std::vector<uint8_t> segment = pieces[index % pieces.size()];
        double round = pieceSeconds * pieces.size();
        if (!shift(segment, round * (index / pieces.size()), scales))
            return false;
        snprintf(line, sizeof(line), "%u.mp4", index);
        if (!writeFile(folder + "/" + line, segment))
            return false;
        char entry[160];
        snprintf(entry, sizeof(entry), "#EXTINF:%.3f,\n%s\n", pieceSeconds, line);
        playlist += entry;
    }
    playlist += "#EXT-X-ENDLIST\n";
    return writeFile(folder + "/stream.m3u8", playlist);
}

class NoRanges final : public Media::RangeFetcher {
public:
    Media::RangeResponse getRange(const std::string&, int64_t, size_t, const std::atomic<bool>&) override
    {
        Media::RangeResponse response;
        response.status = 404;
        return response;
    }
};

// The screen's thread, asking whichever player is up for a picture every 16 ms.
class Screen {
public:
    Screen()
        : m_thread([this] { run(); })
    {
    }

    ~Screen()
    {
        m_stop = true;
        m_thread.join();
    }

    void show(Present::VideoSource* source)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_source = source;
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
            {
                std::lock_guard<std::mutex> locker(m_lock);
                Present::VideoFrame frame;
                if (m_source && !m_background && m_source->videoFrame(frame)) {
                    int texture = FakeDecoder::index(frame.luma);
                    unsigned now = FakeDecoder::generation(texture);
                    if (texture != shown || now != generation)
                        ++m_pictures;
                    shown = texture;
                    generation = now;
                } else
                    shown = -1;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
    }

    std::mutex m_lock;
    Present::VideoSource* m_source { nullptr };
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

bool playing(Biscotti::Player& player, double seconds = 10)
{
    return waitFor([&] { return player.status().state == State::Playing; }, seconds);
}

// The log lines of both players, for the checks on what they said.
class Lines {
public:
    std::function<void(const std::string&)> sink(const char* who)
    {
        return [this, who](const std::string& line) {
            std::lock_guard<std::mutex> locker(m_lock);
            m_lines.push_back(line);
            if (getenv("SWITCH_TEST_LOG"))
                printf("    %s: %s\n", who, line.c_str());
        };
    }

    unsigned count(const char* part)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        unsigned found = 0;
        for (auto& line : m_lines)
            found += line.find(part) != std::string::npos;
        return found;
    }

private:
    std::mutex m_lock;
    std::vector<std::string> m_lines;
};

// The HOME menu: the screen stops asking, the owner and the audio hear the release, and the fake
// decoder fails anything that reaches it until the acquire.
void leaveForHome(Screen& screen, Media::Backend* backend)
{
    screen.setBackground(true);
    Media::HardwareH264::shared().foregroundReleased();
    Media::Audio::Voices::shared().foregroundReleased();
    if (backend)
        backend->foregroundReleased();
    FakeDecoder::setReachable(false);
}

void backFromHome(Screen& screen, Media::Backend* backend)
{
    FakeDecoder::setReachable(true);
    Media::HardwareH264::shared().foregroundAcquired();
    Media::Audio::Voices::shared().foregroundAcquired();
    if (backend)
        backend->foregroundAcquired();
    screen.setBackground(false);
}

// A round trip to HOME. player, when there is one, is whoever plays, and the check is that its
// clock holds while away, the audio's voices with it.
void home(Screen& screen, Media::Backend* backend, Biscotti::Player* player = nullptr, double away = 1)
{
    leaveForHome(screen, backend);
    double leftAt = player ? player->status().currentTime : 0;
    sleepFor(away);
    if (player) {
        double drift = player->status().currentTime - leftAt;
        printf("  the clock moved %.2f s in %.1f s away\n", drift, away);
        check(std::fabs(drift) < 0.2, "the clock holds while away");
    }
    backFromHome(screen, backend);
}

bool picturesComeBack(Screen& screen)
{
    unsigned before = screen.pictures();
    return waitFor([&] { return screen.pictures() > before + 10; }, 4);
}

// HardwareH264's setup hook, which holds the decode thread at the start of the next setup once
// armed, and again when that setup is turned down for the foreground, until the test says go.
class SetupGate {
public:
    void arm()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_armed = true;
        m_reached = -1;
        m_go = -1;
    }

    void hook(bool refused)
    {
        std::unique_lock<std::mutex> locker(m_lock);
        if (!m_armed)
            return;
        int stage = refused ? 1 : 0;
        m_reached = stage;
        m_changed.notify_all();
        m_changed.wait(locker, [this, stage] { return m_go >= stage; });
        if (refused)
            m_armed = false;
    }

    bool reached(int stage, double seconds)
    {
        std::unique_lock<std::mutex> locker(m_lock);
        return m_changed.wait_for(locker, std::chrono::duration<double>(seconds), [this, stage] { return m_reached >= stage; });
    }

    void go(int stage)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_go = stage;
        m_changed.notify_all();
    }

    void disarm()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_armed = false;
        m_go = 1;
        m_changed.notify_all();
    }

private:
    std::mutex m_lock;
    std::condition_variable m_changed;
    bool m_armed = false;
    int m_reached = -1;
    int m_go = -1;
};

// HOME that comes as the decoder's setup begins and is over before that setup, turned down for the
// foreground, gets back to the player: the acquire's setUpAgain() lands while the player's lock is
// free. load starts player on a new lease. The player fails without logging, so its state says.
bool homeDuringSetup(SetupGate& gate, Screen& screen, Biscotti::Player& player, Media::Backend* backend,
    const std::function<void()>& load)
{
    gate.arm();
    load();
    bool atSetup = gate.reached(0, 5);
    if (atSetup)
        leaveForHome(screen, backend);
    gate.go(0);
    bool refused = atSetup && gate.reached(1, 5);
    if (atSetup)
        backFromHome(screen, backend);
    gate.go(1);
    gate.disarm();
    bool back = picturesComeBack(screen);
    bool failed = player.status().state == State::Error;
    printf("  setup %s, %s, pictures %s%s\n", atSetup ? "held" : "never came", refused ? "refused" : "never refused",
        back ? "came back" : "never came back", failed ? ", failed" : "");
    return atSetup && refused && back && !failed;
}

// A holder that only holds, for a lease someone else has.
class Other final : public Media::HardwareH264::Holder {
public:
    void stopDecoding() override { }
    void setUpAgain() override { }
};

// Plays for a while after a start and after coming back from HOME, and says whether pictures went up
// both times.
void playAndHome(const char* what, Biscotti::Player& player, Screen& screen, Media::Backend* backend)
{
    bool started = playing(player);
    unsigned before = screen.pictures();
    sleepFor(1.5);
    unsigned first = screen.pictures() - before;
    home(screen, backend, &player);
    before = screen.pictures();
    bool back = waitFor([&] { return screen.pictures() > before + 10; }, 4);
    printf("  %s: %s, %u pictures in 1.5 s, pictures %s after HOME\n", what, started ? "playing" : "never played", first,
        back ? "came back" : "never came back");
    check(started, "playing starts");
    check(first >= 20, "pictures go up");
    check(back, "pictures come back after HOME");
}

} // namespace

int main(int argc, char** argv)
{
    if (argc != 6) {
        fprintf(stderr, "switch-test <live init.mp4> <live segment a> <live segment b> <vod init.mp4> <vod segment>\n");
        return 2;
    }
    const char* temporary = getenv("TMPDIR");
    std::string pattern = std::string(temporary && *temporary ? temporary : "/tmp") + "/switch-test-XXXXXX";
    std::vector<char> name(pattern.begin(), pattern.end());
    name.push_back(0);
    if (!mkdtemp(name.data())) {
        perror("mkdtemp");
        return 1;
    }
    std::string folder = name.data();
    std::string live = folder + "/live";
    std::string vod = folder + "/vod";
    mkdir(live.c_str(), 0755);
    mkdir(vod.c_str(), 0755);
    if (!writeClip(live, readFile(argv[1]), { readFile(argv[2]), readFile(argv[3]) }, 2, 20)
        || !writeClip(vod, readFile(argv[4]), { readFile(argv[5]) }, 10, 3)) {
        fprintf(stderr, "couldn't write the clips in %s\n", folder.c_str());
        return 1;
    }
    std::string liveUrl = "file://" + live + "/stream.m3u8";
    std::string vodUrl = "file://" + vod + "/stream.m3u8";

    Lines lines;
    Screen screen;
    SetupGate gate;
    Media::HardwareH264::shared().setSetupHook([&gate](bool refused) { gate.hook(refused); });
    unsigned setups = FakeDecoder::setups();

    // StreamPlayer's fetcher has to outlive it, so the live replays come first.
    Media::ReplayFetcher firstLive(liveUrl);
    Media::ReplayFetcher secondLive(liveUrl);
    std::string error;
    if (!firstLive.load(error) || !secondLive.load(error)) {
        fprintf(stderr, "the live clip didn't read: %s\n", error.c_str());
        return 1;
    }

    Present::VideoSource* playerScreen = nullptr;
    auto player = SwitchTest::makeLivePlayer(firstLive, lines.sink("player"), playerScreen);
    Media::FfmpegBackend::Options backendOptions;
    backendOptions.log = lines.sink("backend");
    auto backend = std::make_unique<Media::FfmpegBackend>(backendOptions);
    printf("both players made: the block set aside %u time%s\n", FakeDecoder::reserves(), FakeDecoder::reserves() == 1 ? "" : "s");
    check(FakeDecoder::reserves() == 1, "the block gets set aside once for both");

    printf("live through StreamPlayer\n");
    screen.show(playerScreen);
    player->load(firstLive.url(), 0);
    player->play();
    playAndHome("live", *player, screen, nullptr);
    check(lines.count("release waited") == 1, "the release waits for StreamPlayer's decoder");

    // HOME at the edges of a load, with setup and cleanup slow the way H264DEC's are, so a release
    // can land while the lease is being taken, between the take and the setup, or during either.
    printf("HOME at a load\n");
    FakeDecoder::setSetupTime(std::chrono::milliseconds(150));
    for (int delay : { 0, 20, 60, 150, 300 }) {
        player->load(firstLive.url(), 0);
        player->play();
        sleepFor(delay / 1000.0);
        home(screen, nullptr, nullptr, 0.5);
        bool back = picturesComeBack(screen);
        printf("  HOME %d ms into a load: pictures %s\n", delay, back ? "came back" : "never came back");
        check(back, "pictures come back after HOME at a load");
    }

    // A load while the decoder sets up empties the queue the keyframe that opened it sat in.
    printf("a load during setup\n");
    for (int run = 0; run < 3; ++run) {
        player->unload();
        FakeDecoder::holdCalls(WIIU_DECODER_CALL_SETUP);
        player->load(secondLive.url(), 0);
        player->play();
        bool held = FakeDecoder::waitForHeldCall(std::chrono::milliseconds(5000));
        player->load(firstLive.url(), 0);
        player->play();
        FakeDecoder::letCallsGo();
        bool plays = playing(*player);
        printf("  load during setup %d: setup %s, %s\n", run, held ? "held" : "never came", plays ? "plays" : "never plays");
        check(held && plays, "the player plays after a load during setup");
    }
    FakeDecoder::setSetupTime(std::chrono::milliseconds(0));
    check(!lines.count("didn't start"), "and no setup fails for it");

    // The release before the take: someone else has the lease when HOME comes and gives it back
    // while away, so the player takes it without the foreground and has to wait for the acquire.
    printf("HOME while another holder has the lease\n");
    {
        Other other;
        player->unload();
        auto lease = Media::HardwareH264::shared().take(other, std::chrono::milliseconds(2000));
        check(lease != nullptr, "the other holder takes it");
        player->load(firstLive.url(), 0);
        player->play();
        sleepFor(0.3);
        screen.setBackground(true);
        Media::HardwareH264::shared().foregroundReleased();
        Media::Audio::Voices::shared().foregroundReleased();
        FakeDecoder::setReachable(false);
        lease.reset();
        sleepFor(0.5);
        FakeDecoder::setReachable(true);
        Media::HardwareH264::shared().foregroundAcquired();
        Media::Audio::Voices::shared().foregroundAcquired();
        screen.setBackground(false);
        bool back = picturesComeBack(screen);
        printf("  lease taken while away: pictures %s\n", back ? "came back" : "never came back");
        check(back, "pictures come after the acquire");
        check(!lines.count("didn't start"), "without a failed start");
    }

    printf("HOME between the take and a setup that sees it\n");
    {
        player->unload();
        bool back = homeDuringSetup(gate, screen, *player, nullptr, [&] {
            player->load(firstLive.url(), 0);
            player->play();
        });
        check(back, "StreamPlayer sets up again after a setup HOME turned down, without failing");
    }

    printf("VOD through FfmpegBackend\n");
    player->unload();
    screen.show(backend.get());
    backend->load(vodUrl, 5);
    backend->play();
    playAndHome("VOD", *backend, screen, backend.get());
    check(!lines.count("another player kept the video decoder"), "the backend gets the lease");

    printf("HOME between the backend's take and a setup that sees it\n");
    {
        backend->unload();
        bool back = homeDuringSetup(gate, screen, *backend, backend.get(), [&] {
            backend->load(vodUrl, 5);
            backend->play();
        });
        check(back, "FfmpegBackend sets up again after a setup HOME turned down, without failing");
    }

    printf("live again through a new StreamPlayer\n");
    unsigned waitedBefore = lines.count("release waited");
    backend->unload();
    screen.show(nullptr);
    player.reset();
    player = SwitchTest::makeLivePlayer(secondLive, lines.sink("player"), playerScreen);
    screen.show(playerScreen);
    player->load(secondLive.url(), 0);
    player->play();
    playAndHome("live again", *player, screen, nullptr);
    check(lines.count("release waited") > waitedBefore, "the new player's release waits for its decoder too");
    check(!lines.count("didn't start"), "every setup works");

    // A paused stream the screen never asks for, the way a page in the back/forward cache leaves
    // one, gets no texture back: after PLAYER_TEXTURE_WAIT it gives the decoder back and its load
    // fails instead of holding the decoder for good.
    printf("a paused stream the screen never asks for\n");
    {
        player->unload();
        screen.show(nullptr);
        player.reset();
        setenv("PLAYER_TEXTURE_WAIT", "1", 1);
        player = SwitchTest::makeLivePlayer(secondLive, lines.sink("player"), playerScreen);
        unsetenv("PLAYER_TEXTURE_WAIT");
        screen.setBackground(true);
        screen.show(playerScreen);
        player->load(secondLive.url(), 0);
        player->play();
        sleepFor(1);
        player->pause();
        bool failed = waitFor([&] { return lines.count("for a texture with no call from the screen") > 0; }, 8);
        printf("  %s\n", failed ? "the load failed" : "still waiting after 8 s");
        check(failed, "a texture wait with no screen call gives the decoder back and fails the load");
        screen.setBackground(false);
        player->unload();
    }

    screen.show(nullptr);
    player.reset();
    backend.reset();
    Media::HardwareH264::shared().setSetupHook(nullptr);
    printf("%u setups, %u contract failures, %u textures overwritten on screen, block set aside %u time%s\n",
        FakeDecoder::setups() - setups, FakeDecoder::failures(), screen.overwritten(), FakeDecoder::reserves(),
        FakeDecoder::reserves() == 1 ? "" : "s");
    check(FakeDecoder::setups() - setups >= 6, "each start and each return from HOME sets up");
    check(!FakeDecoder::failures(), "no decoder call the lease doesn't allow");
    check(!screen.overwritten(), "no texture decoded into while on screen");
    check(FakeDecoder::reserves() == 1, "nothing sets the block aside again");

    std::string clean = "rm -rf '" + folder + "'";
    if (system(clean.c_str()))
        fprintf(stderr, "couldn't remove %s\n", folder.c_str());
    printf("%s\n", failures ? "FAIL" : "OK");
    return failures ? 1 : 0;
}
