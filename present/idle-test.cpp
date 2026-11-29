// The idle manager on the Mac, on a fake clock with fake players: the switches, what counts as a
// video really playing, the screensaver's start, moves, fades and wakes, the GamePad samples it
// swallows, motion, the page's hold, the card and the places it picks. make idle-test runs it.

#include <algorithm>
#include "Idle.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace Present;

static int failures = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);   \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

using State = IdlePlayer::State;

// VPAD_BUTTON_A.
constexpr uint32_t kButtonA = 0x8000;

struct Rig {
    double now { 0 };
    std::vector<IdlePlayer> players;
    std::vector<std::string> lines;
    // Playing players' positions move every frame.
    bool progress { true };
    IdleManager manager;

    explicit Rig(IdleSettings settings = { }, uint32_t seed = 7)
        : manager(settings, hooks(), seed)
    {
    }

    IdleManager::Hooks hooks()
    {
        IdleManager::Hooks hooks;
        hooks.now = [this] { return now; };
        hooks.log = [this](const std::string& line) { lines.push_back(line); };
        hooks.players = [this] { return players; };
        return hooks;
    }

    // Frames at 60 a second for ms, with the players' clocks running along.
    void run(double ms)
    {
        double end = now + ms;
        while (now < end) {
            double step = std::min(1000.0 / 60, end - now);
            now += step;
            for (auto& player : players) {
                player.stateMs += step;
                if (progress && player.state == State::Playing && player.quietMs >= 0)
                    player.quietMs = 0;
                else if (player.quietMs >= 0)
                    player.quietMs += step;
            }
            manager.tick();
        }
    }

    bool said(const std::string& start) const
    {
        for (auto& line : lines) {
            if (!line.compare(0, start.size(), start))
                return true;
        }
        return false;
    }

    bool up() const { return manager.state() == IdleState::Screensaver; }
};

static IdlePlayer player(const char* name, State state, double stateMs = 0, double quietMs = -1, bool audio = false)
{
    IdlePlayer out;
    out.name = name;
    out.state = state;
    out.stateMs = stateMs;
    out.quietMs = quietMs;
    out.audioOnly = audio;
    return out;
}

static IdleManager::GamePad pad(uint32_t hold = 0, bool touched = false)
{
    IdleManager::GamePad sample;
    sample.hold = hold;
    sample.touched = touched;
    sample.acc[2] = -1;
    return sample;
}

static bool inside(const IdleRect& place, const IdleRect& safe)
{
    return place.x >= safe.x && place.y >= safe.y && place.x + place.width <= safe.x + safe.width
        && place.y + place.height <= safe.y + safe.height;
}

static void settings()
{
    auto none = [](const char*) -> const char* { return nullptr; };
    auto on = IdleSettings::read(true, none);
    CHECK(on.on && on.screensaverSeconds == 900 && on.moveSeconds == 30 && !on.phoneWakes && !on.keepApd);
    CHECK(!IdleSettings::read(false, none).on);
    CHECK(on.line() == "idle: IDLE=1 IDLE_SCREENSAVER_SECONDS=900 IDLE_SCREENSAVER_MOVE_SECONDS=30 IDLE_PHONE_COMMANDS_WAKE=0 IDLE_APD=system IDLE_ART_MAX_PIXELS=4194304");

    auto set = [](const char* name) -> const char* {
        std::string key = name;
        if (key == "IDLE")
            return "1";
        if (key == "IDLE_SCREENSAVER_SECONDS")
            return "30";
        if (key == "IDLE_SCREENSAVER_MOVE_SECONDS")
            return "8";
        if (key == "IDLE_PHONE_COMMANDS_WAKE")
            return "1";
        if (key == "IDLE_APD")
            return "keep";
        return nullptr;
    };
    auto changed = IdleSettings::read(false, set);
    CHECK(changed.on && changed.screensaverSeconds == 30 && changed.moveSeconds == 8 && changed.phoneWakes && changed.keepApd);

    auto odd = [](const char* name) -> const char* {
        std::string key = name;
        if (key == "IDLE")
            return "yes";
        if (key == "IDLE_SCREENSAVER_SECONDS")
            return "1";
        if (key == "IDLE_SCREENSAVER_MOVE_SECONDS")
            return "soon";
        if (key == "IDLE_APD")
            return "always";
        return nullptr;
    };
    auto clamped = IdleSettings::read(true, odd);
    CHECK(clamped.on && clamped.screensaverSeconds == 5 && clamped.moveSeconds == 30 && !clamped.keepApd);
}

static void videoCheck()
{
    using Check = IdleVideoCheck;
    CHECK(!Check::of({ }).held);
    CHECK(Check::of({ player("a", State::Playing, 60000, 100) }).held);
    CHECK(Check::of({ player("a", State::Preparing, 1000) }).held);
    // Never started: preparing past 30 s with no position.
    auto never = Check::of({ player("a", State::Preparing, 31000) });
    CHECK(!never.held && never.stuck.size() == 1);
    // Paused for up to 20 frames still holds it off, and past that doesn't.
    CHECK(Check::of({ player("a", State::Paused, 300) }).held);
    CHECK(!Check::of({ player("a", State::Paused, 400) }).held);
    CHECK(!Check::of({ player("a", State::Ended) }).held);
    CHECK(!Check::of({ player("a", State::Failed) }).held);
    // Buffering: fine for 30 s, stuck after, whenever the position last moved.
    CHECK(Check::of({ player("a", State::Buffering, 29000, 120000) }).held);
    auto stuck = Check::of({ player("a", State::Buffering, 31000, 40000) });
    CHECK(!stuck.held && stuck.stuck.size() == 1 && stuck.stuck[0] == "a buffering 31 s with no progress");
    // Playing with a frozen position is stuck too.
    CHECK(!Check::of({ player("a", State::Playing, 600000, 45000) }).held);
    CHECK(Check::of({ player("a", State::Seeking, 2000, 90000) }).held);
    // Two players: the paused one doesn't count, the playing one does.
    auto two = Check::of({ player("a", State::Paused, 5000), player("b", State::Playing, 5000, 10) });
    CHECK(two.held && two.who == "b");
    // Audio alone never holds it off.
    CHECK(!Check::of({ player("music", State::Playing, 5000, 10, true) }).held);
}

static void placer()
{
    IdleRect tv = IdleManager::safeArea(1280, 720);
    IdleRect pad = IdleManager::safeArea(854, 480);
    CHECK(tv.x == 64 && tv.y == 36 && tv.width == 1152 && tv.height == 648);
    for (const IdleRect& safe : { tv, pad }) {
        IdlePlacer place(42);
        int width = safe.width * 10 / 36;
        IdleRect last = place.next(safe, width, width, nullptr);
        CHECK(inside(last, safe));
        for (int i = 0; i < 2000; ++i) {
            IdleRect next = place.next(safe, width, width, &last);
            CHECK(inside(next, safe));
            CHECK(std::hypot(next.x - last.x, next.y - last.y) >= width / 2.0);
            last = next;
        }
    }
    IdlePlacer a(5), b(5), c(6);
    IdleRect first = a.next(tv, 320, 200, nullptr);
    IdleRect same = b.next(tv, 320, 200, nullptr);
    IdleRect other = c.next(tv, 320, 200, nullptr);
    CHECK(first.x == same.x && first.y == same.y);
    CHECK(first.x != other.x || first.y != other.y);
    // Too big for the area: as big as fits, at its corner.
    IdleRect big = a.next(pad, 5000, 5000, nullptr);
    CHECK(inside(big, pad) && big.width == pad.width);
}

static void screensaver()
{
    {
        Rig rig;
        CHECK(rig.said("idle: IDLE=1"));
        rig.run(899000);
        CHECK(!rig.up());
        rig.run(2000);
        CHECK(rig.up());
        CHECK(rig.said("idle: screensaver on at "));
        CHECK(rig.manager.changes() == 1);
        IdleScene scene = rig.manager.scene();
        CHECK(scene.up && inside(scene.place[0], IdleManager::safeArea(1280, 720))
            && inside(scene.place[1], IdleManager::safeArea(854, 480)));
        // A quarter of each screen's width, square before an asset is set.
        CHECK(scene.place[0].width == 320 && scene.place[1].width == 213 && scene.place[1].height == 213);
        // Fades in over half a second to 70 percent.
        rig.run(600);
        CHECK(rig.manager.scene().alpha == IdleManager::kBrightness);
        // Shown and still: nothing changes from frame to frame.
        uint32_t serial = rig.manager.scene().serial;
        rig.run(20000);
        CHECK(rig.manager.scene().serial == serial);
        // About 30 s after it came on, it fades out, moves and fades in.
        IdleRect before = rig.manager.scene().place[0];
        rig.run(9500);
        CHECK(rig.said("idle: moved to "));
        CHECK(rig.manager.scene().place[0].x != before.x || rig.manager.scene().place[0].y != before.y);
        // Any input ends it at once.
        rig.manager.activity(IdleInput::Keyboard);
        CHECK(!rig.up() && !rig.manager.scene().up && rig.said("idle: woke by keyboard"));
        CHECK(rig.manager.changes() == 2);
        rig.run(899000);
        CHECK(!rig.up());
        rig.run(2000);
        CHECK(rig.up());
    }
    {
        // Fading: alpha goes down then up around a move, never past the brightness.
        IdleSettings quick;
        quick.screensaverSeconds = 10;
        quick.moveSeconds = 4;
        Rig rig(quick);
        rig.run(11000);
        float least = 1, most = 0;
        for (int i = 0; i < 300; ++i) {
            rig.run(1000.0 / 60);
            least = std::min(least, rig.manager.scene().alpha);
            most = std::max(most, rig.manager.scene().alpha);
        }
        CHECK(least < 0.05f && most == IdleManager::kBrightness);
    }
    {
        // IDLE=0 never shows it.
        IdleSettings off;
        off.on = false;
        Rig rig(off);
        rig.run(3600000);
        CHECK(!rig.up());
    }
    {
        // An asset's aspect sets the height.
        Rig rig;
        rig.manager.setAsset(2.0f, 0.25f);
        rig.run(901000);
        CHECK(rig.manager.scene().place[0].width == 320 && rig.manager.scene().place[0].height == 160);
    }
}

static void videos()
{
    {
        // Playing for an hour holds it off; a pause past 20 frames starts the 15 minutes from there.
        Rig rig;
        rig.players = { player("player 1", State::Playing, 0, 0) };
        rig.run(3600000);
        CHECK(!rig.up() && rig.said("idle: held off by video player 1"));
        rig.players[0] = player("player 1", State::Paused);
        rig.run(899000);
        CHECK(!rig.up());
        rig.run(2000);
        CHECK(rig.up());
    }
    {
        // A pause and the same player again says it once; the next player says it again.
        Rig rig;
        rig.players = { player("player 1", State::Playing, 0, 0) };
        rig.run(2000);
        rig.players[0] = player("player 1", State::Paused);
        rig.run(2000);
        rig.players[0] = player("player 1", State::Playing, 0, 0);
        rig.run(2000);
        rig.players[0] = player("player 2", State::Playing, 0, 0);
        rig.run(2000);
        CHECK(std::count(rig.lines.begin(), rig.lines.end(), "idle: held off by video player 1") == 1);
        CHECK(rig.said("idle: held off by video player 2"));
    }
    {
        // Stuck buffering: held off for 30 s, then counts as stopped.
        Rig rig;
        rig.players = { player("player 1", State::Buffering, 0, 5000) };
        rig.run(29000);
        CHECK(!rig.said("idle: video player 1 buffering"));
        rig.run(2000);
        CHECK(rig.said("idle: video player 1 buffering 30 s with no progress, counts as stopped"));
        rig.run(900000);
        CHECK(rig.up());
    }
    {
        // A video that starts while the screensaver is up ends it; ended, failed and removed ones
        // let it come back.
        Rig rig;
        rig.run(901000);
        CHECK(rig.up());
        rig.players = { player("player 2", State::Preparing) };
        rig.run(600);
        CHECK(!rig.up() && rig.said("idle: woke by video player 2"));
        rig.players[0] = player("player 2", State::Ended);
        rig.run(901000);
        CHECK(rig.up());
        rig.players = { player("player 2", State::Playing, 0, 0) };
        rig.run(600);
        CHECK(!rig.up());
        rig.players.clear();
        rig.run(901000);
        CHECK(rig.up());
        rig.players = { player("player 3", State::Seeking) };
        rig.run(600);
        CHECK(!rig.up());
        rig.players[0] = player("player 3", State::Failed);
        rig.run(901000);
        CHECK(rig.up());
    }
    {
        // Two players: one paused, one playing holds it off until it stops too.
        Rig rig;
        rig.players = { player("player 1", State::Paused, 60000), player("player 2", State::Playing, 0, 0) };
        rig.run(20 * 60000);
        CHECK(rig.said("idle: screensaver on at") == false);
        rig.players[1] = player("player 2", State::Paused);
        rig.run(901000);
        CHECK(rig.up());
    }
    {
        // Music alone doesn't hold it off, and with IDLE_APD=keep, holds auto power-down off
        // while the screensaver shows.
        IdleSettings keep;
        keep.keepApd = true;
        Rig rig(keep);
        rig.players = { player("audio 1", State::Playing, 0, 0, true) };
        rig.run(901000);
        CHECK(rig.up() && rig.manager.holdApd());
        Rig plain;
        plain.players = { player("audio 1", State::Playing, 0, 0, true) };
        plain.run(901000);
        CHECK(plain.up() && !plain.manager.holdApd());
        Rig spotify(keep);
        spotify.manager.setAudioPlaying(true);
        spotify.run(901000);
        CHECK(spotify.manager.holdApd());
        spotify.manager.setAudioPlaying(false);
        CHECK(!spotify.manager.holdApd());
    }
}

static void home()
{
    Rig rig;
    rig.run(901000);
    CHECK(rig.up());
    rig.manager.homeReleased();
    CHECK(!rig.up() && rig.said("idle: woke by HOME"));
    // Under HOME the timer stands still.
    rig.run(2000000);
    CHECK(!rig.up());
    rig.manager.homeAcquired();
    rig.run(899000);
    CHECK(!rig.up());
    rig.run(2000);
    CHECK(rig.up());
}

static void gamePad()
{
    {
        // While active, nothing gets swallowed.
        Rig rig;
        CHECK(!rig.manager.gamePad(pad(kButtonA)));
        CHECK(!rig.manager.gamePad(pad()));
        CHECK(!rig.manager.gamePad(pad(0, true)));
        CHECK(!rig.manager.gamePad(pad()));
    }
    {
        // The press that wakes it is taken until it's let go, and the next press goes through.
        Rig rig;
        rig.run(901000);
        CHECK(rig.manager.gamePad(pad(kButtonA)));
        CHECK(!rig.up() && rig.said("idle: woke by button"));
        CHECK(rig.manager.gamePad(pad(kButtonA)));
        CHECK(rig.manager.gamePad(pad()));
        CHECK(!rig.manager.gamePad(pad(kButtonA)));
    }
    {
        // A touch the same, through its moves.
        Rig rig;
        rig.run(901000);
        CHECK(rig.manager.gamePad(pad(0, true)));
        CHECK(rig.said("idle: woke by touch"));
        CHECK(rig.manager.gamePad(pad(0, true)));
        CHECK(rig.manager.gamePad(pad(0, false)));
        CHECK(!rig.manager.gamePad(pad(0, true)));
    }
    {
        // A stick pushed wakes it and is taken until it's back.
        Rig rig;
        rig.run(901000);
        auto pushed = pad();
        pushed.sticks[1] = 0.8f;
        CHECK(rig.manager.gamePad(pushed));
        CHECK(rig.said("idle: woke by stick"));
        CHECK(rig.manager.gamePad(pushed));
        CHECK(rig.manager.gamePad(pad()));
        CHECK(!rig.manager.gamePad(pushed));
    }
    {
        // Picking it up wakes it and takes nothing.
        Rig rig;
        rig.run(901000);
        bool taken = false;
        for (int i = 0; i < 10; ++i) {
            auto tilt = pad();
            tilt.gyro[0] = 0.2f;
            taken = taken || rig.manager.gamePad(tilt);
        }
        CHECK(!taken && !rig.up() && rig.said("idle: woke by motion (0.20 turns a second"));
    }
}

static void motion()
{
    {
        // On a table: gyro noise of a few thousandths and a hundredth of a g, for ten minutes.
        IdleMotion still;
        uint32_t seed = 1;
        auto noise = [&seed](float size) {
            seed = seed * 1664525 + 1013904223;
            return size * ((seed >> 8) / 8388608.0f - 1);
        };
        bool woke = false;
        for (int i = 0; i < 36000; ++i) {
            float gyro[3] = { noise(0.004f), noise(0.004f), noise(0.004f) };
            float acc[3] = { noise(0.01f), noise(0.01f), -1 + noise(0.01f) };
            woke = woke || still.feed(gyro, acc);
        }
        CHECK(!woke);
    }
    {
        // A knock: two samples of a jolt.
        IdleMotion knocked;
        float rest[3] = { 0, 0, 0 };
        float down[3] = { 0, 0, -1 };
        float jolt[3] = { 0.1f, 0.3f, -1.4f };
        bool woke = false;
        for (int i = 0; i < 60; ++i)
            woke = woke || knocked.feed(rest, down);
        woke = woke || knocked.feed(rest, jolt) || knocked.feed(rest, jolt);
        for (int i = 0; i < 60; ++i)
            woke = woke || knocked.feed(rest, down);
        CHECK(!woke);
    }
    {
        // Tilted by hand: wakes on the third sample.
        IdleMotion tilted;
        float turn[3] = { 0, 0.15f, 0.05f };
        float down[3] = { 0, 0, -1 };
        CHECK(!tilted.feed(turn, down));
        CHECK(!tilted.feed(turn, down));
        CHECK(tilted.feed(turn, down));
        CHECK(!tilted.feed(turn, down));
    }
    {
        // Lifted with no turn: the acceleration leaves its average.
        IdleMotion lifted;
        float rest[3] = { 0, 0, 0 };
        float down[3] = { 0, 0, -1 };
        float up[3] = { 0, 0.2f, -1.25f };
        for (int i = 0; i < 60; ++i)
            lifted.feed(rest, down);
        CHECK(!lifted.feed(rest, up) && !lifted.feed(rest, up) && lifted.feed(rest, up));
    }
}

static void others()
{
    {
        // The Wii Remote: presses count, a pointer only past the tremor.
        Rig rig;
        rig.run(901000);
        rig.manager.wiimotePointer(0.5f, 0.5f);
        rig.manager.wiimotePointer(0.505f, 0.5f);
        CHECK(rig.up());
        rig.manager.wiimotePointer(0.53f, 0.5f);
        CHECK(!rig.up() && rig.said("idle: woke by pointer"));
        rig.run(901000);
        rig.manager.wiimotePress();
        CHECK(!rig.up() && rig.said("idle: woke by Wii Remote"));
    }
    {
        // A phone's commands don't count unless IDLE_PHONE_COMMANDS_WAKE=1.
        Rig rig;
        rig.run(901000);
        rig.manager.phoneCommand();
        CHECK(rig.up());
        IdleSettings phone;
        phone.phoneWakes = true;
        Rig wakes(phone);
        wakes.run(901000);
        wakes.manager.phoneCommand();
        CHECK(!wakes.up() && wakes.said("idle: woke by phone"));
    }
    {
        // The page's hold: no screensaver while held, for at most 30 minutes past when it was due.
        Rig rig;
        rig.manager.keepAwake(true);
        rig.run(901000);
        CHECK(!rig.up());
        rig.run(29 * 60000);
        CHECK(!rig.up());
        rig.run(60000);
        CHECK(rig.up());
        Rig released;
        released.manager.keepAwake(true);
        released.run(1000000);
        released.manager.keepAwake(false);
        released.run(100);
        CHECK(released.up());
        // A hold doesn't end a screensaver that's up.
        released.manager.keepAwake(true);
        released.run(1000);
        CHECK(released.up());
    }
    {
        // A new card never wakes it, and fades over in place.
        Rig rig;
        IdleCard first { "Song", "Artist", "Album", "https://i.scdn.co/image/a" };
        rig.manager.setCard(first);
        rig.run(901000);
        uint32_t version = 0;
        rig.manager.card(version);
        CHECK(rig.manager.scene().card == version);
        rig.run(2000);
        IdleRect at = rig.manager.scene().place[0];
        IdleCard second { "Next", "Artist", "Album", "https://i.scdn.co/image/b" };
        rig.manager.setCard(second);
        CHECK(rig.up());
        rig.run(200);
        CHECK(rig.manager.scene().alpha < IdleManager::kBrightness);
        rig.run(2 * IdleManager::kFadeMs);
        rig.manager.card(version);
        CHECK(rig.up() && rig.manager.scene().card == version);
        CHECK(rig.manager.scene().place[0].x == at.x && rig.manager.scene().place[0].y == at.y);
        CHECK(rig.manager.scene().alpha == IdleManager::kBrightness);
        // The same card again changes nothing.
        rig.manager.setCard(second);
        uint32_t again = 0;
        rig.manager.card(again);
        CHECK(again == version);
    }
}

int main()
{
    settings();
    videoCheck();
    placer();
    screensaver();
    videos();
    home();
    gamePad();
    motion();
    others();
    if (failures) {
        std::printf("idle-test: %d failed\n", failures);
        return 1;
    }
    std::printf("idle-test: all passed\n");
    return 0;
}
