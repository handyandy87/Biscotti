// The screensaver's idle manager. After IDLE_SCREENSAVER_SECONDS with no user input and no video
// really playing, both screens go black with one of the app's assets on each (or, for an app that
// sets a card, the card), at about 70 percent brightness, at a random place inside each screen's
// safe area that jumps every IDLE_SCREENSAVER_MOVE_SECONDS with a short fade out and in. Any user
// input ends it at once, and the press or touch that woke it goes no further.
//
// Dimming isn't this: the system dims both screens on its own timer and undims them on its own
// inputs, and ScreenWake is the only thing that tells it about videos. This only decides when the
// screensaver shows.
//
// User input is the GamePad's buttons, sticks, touches and motion, the Wii Remote's buttons, scrolls
// and pointer moves past kPointerMove, the keyboard and HOME. A phone's remote commands count only
// with IDLE_PHONE_COMMANDS_WAKE=1. Timers, page scripts and the network never count.
//
// Nothing here is the console's, so the Mac can run it on a fake clock. Every call takes the one
// lock, so any thread may make it.
//
// Provisional.

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace Present {

// In a screen's pixels.
struct IdleRect {
    int x { 0 };
    int y { 0 };
    int width { 0 };
    int height { 0 };
};

enum class IdleInput : uint8_t {
    Touch,
    Button,
    Stick,
    Motion,
    Wiimote,
    Pointer,
    Keyboard,
    Home,
    Phone,
};

inline const char* idleInputName(IdleInput input)
{
    switch (input) {
    case IdleInput::Touch:
        return "touch";
    case IdleInput::Button:
        return "button";
    case IdleInput::Stick:
        return "stick";
    case IdleInput::Motion:
        return "motion";
    case IdleInput::Wiimote:
        return "Wii Remote";
    case IdleInput::Pointer:
        return "pointer";
    case IdleInput::Keyboard:
        return "keyboard";
    case IdleInput::Home:
        return "HOME";
    case IdleInput::Phone:
        return "phone";
    }
    return "input";
}

// The switches, from env.txt.
struct IdleSettings {
    // IDLE=0|1. Default on for the apps that ask for it.
    bool on { true };
    // IDLE_SCREENSAVER_SECONDS, 5 to 86400.
    double screensaverSeconds { 900 };
    // IDLE_SCREENSAVER_MOVE_SECONDS, 2 to 3600.
    double moveSeconds { 30 };
    // IDLE_PHONE_COMMANDS_WAKE=0|1.
    bool phoneWakes { false };
    // IDLE_APD=system|keep: keep holds auto power-down off while the screensaver shows and audio
    // plays.
    bool keepApd { false };
    // IDLE_ART_MAX_PIXELS, 65536 to 33554432: the most pixels the card's artwork may have once decoded.
    uint32_t artMaxPixels { 4194304 };

    // appSeconds is the app's default for IDLE_SCREENSAVER_SECONDS.
    static IdleSettings read(bool appOn, const std::function<const char*(const char*)>& get = getenv, double appSeconds = 900)
    {
        IdleSettings settings;
        auto flag = [&](const char* name, bool fallback) {
            const char* value = get(name);
            if (value && !strcmp(value, "0"))
                return false;
            if (value && !strcmp(value, "1"))
                return true;
            return fallback;
        };
        auto seconds = [&](const char* name, double fallback, double least, double most) {
            const char* value = get(name);
            if (!value || !*value)
                return fallback;
            char* end = nullptr;
            double number = strtod(value, &end);
            if (end == value || *end || !std::isfinite(number))
                return fallback;
            return std::clamp(number, least, most);
        };
        settings.on = flag("IDLE", appOn);
        settings.screensaverSeconds = seconds("IDLE_SCREENSAVER_SECONDS", std::clamp(appSeconds, 5.0, 86400.0), 5, 86400);
        settings.moveSeconds = seconds("IDLE_SCREENSAVER_MOVE_SECONDS", 30, 2, 3600);
        settings.phoneWakes = flag("IDLE_PHONE_COMMANDS_WAKE", false);
        const char* apd = get("IDLE_APD");
        settings.keepApd = apd && !strcmp(apd, "keep");
        settings.artMaxPixels = static_cast<uint32_t>(seconds("IDLE_ART_MAX_PIXELS", 4194304, 65536, 33554432));
        return settings;
    }

    std::string line() const
    {
        char text[224];
        snprintf(text, sizeof(text), "idle: IDLE=%d IDLE_SCREENSAVER_SECONDS=%g IDLE_SCREENSAVER_MOVE_SECONDS=%g IDLE_PHONE_COMMANDS_WAKE=%d IDLE_APD=%s IDLE_ART_MAX_PIXELS=%u",
            on ? 1 : 0, screensaverSeconds, moveSeconds, phoneWakes ? 1 : 0, keepApd ? "keep" : "system", static_cast<unsigned>(artMaxPixels));
        return text;
    }
};

// One player as ScreenWake last heard of it.
struct IdlePlayer {
    enum class State : uint8_t {
        Preparing,
        Playing,
        Buffering,
        Seeking,
        Paused,
        Ended,
        Failed,
    };
    std::string name;
    State state { State::Preparing };
    // How long it has been in state, and since its position last changed, in ms. quietMs is
    // negative when the position never changed.
    double stateMs { 0 };
    double quietMs { -1 };
    // An <audio> element, or anything else with no picture.
    bool audioOnly { false };
};

// Whether the players hold the screensaver off: a video that is preparing, playing, buffering or
// seeking, whose position moved in the last kStuckMs or that got into that state less than kStuckMs
// ago, or one paused for no more than 20 frames. Paused longer, ended, failed and stuck ones don't,
// and neither does audio alone. Going by the position and not the element's size, a video playing in
// a hidden or tiny element holds it off too.
struct IdleVideoCheck {
    static constexpr double kStuckMs = 30000;
    static constexpr double kPauseMs = 20 * 1000.0 / 60;

    bool held { false };
    // The first player holding it off.
    std::string who;
    // Each stuck video's name and why, for the log.
    std::vector<std::string> stuck;

    static IdleVideoCheck of(const std::vector<IdlePlayer>& players)
    {
        IdleVideoCheck check;
        for (auto& player : players) {
            if (player.audioOnly)
                continue;
            bool going = false;
            switch (player.state) {
            case IdlePlayer::State::Preparing:
            case IdlePlayer::State::Playing:
            case IdlePlayer::State::Buffering:
            case IdlePlayer::State::Seeking: {
                double quiet = player.quietMs < 0 ? player.stateMs : std::min(player.stateMs, player.quietMs);
                going = quiet <= kStuckMs;
                if (!going) {
                    char why[128];
                    snprintf(why, sizeof(why), "%s %s %.0f s with no progress", player.name.c_str(), stateName(player.state), quiet / 1000);
                    check.stuck.push_back(why);
                }
                break;
            }
            case IdlePlayer::State::Paused:
                going = player.stateMs <= kPauseMs;
                break;
            case IdlePlayer::State::Ended:
            case IdlePlayer::State::Failed:
                break;
            }
            if (going && !check.held) {
                check.held = true;
                check.who = player.name;
            }
        }
        return check;
    }

    static const char* stateName(IdlePlayer::State state)
    {
        switch (state) {
        case IdlePlayer::State::Preparing:
            return "preparing";
        case IdlePlayer::State::Playing:
            return "playing";
        case IdlePlayer::State::Buffering:
            return "buffering";
        case IdlePlayer::State::Seeking:
            return "seeking";
        case IdlePlayer::State::Paused:
            return "paused";
        case IdlePlayer::State::Ended:
            return "ended";
        case IdlePlayer::State::Failed:
            return "failed";
        }
        return "?";
    }
};

// Picking the GamePad up or tilting it, from VPAD's gyro (turns a second, 1 is 360 degrees a
// second) and accelerometer (g). It wakes when the rotation rate passes kTurnRate, or the
// acceleration moves kAccelChange off its slow average, for kSamples samples in a row. A GamePad
// lying still reads a few thousandths of a turn a second and a hundredth of a g of noise, and a
// knock on the table spikes for a sample or two, so neither wakes it; a hand picking it up turns it
// at 0.1 to 0.5 turns a second for a good part of a second.
class IdleMotion {
public:
    // 18 degrees a second, about five times what a GamePad on a table reads.
    static constexpr float kTurnRate = 0.05f;
    static constexpr float kAccelChange = 0.12f;
    static constexpr int kSamples = 3;
    // The average follows the acceleration over about 32 samples, half a second at 60 a second.
    static constexpr float kFollow = 1.0f / 32;

    // One sample. True when it's the kSamples-th in a row past either threshold.
    bool feed(const float gyro[3], const float acc[3])
    {
        float turn = std::sqrt(gyro[0] * gyro[0] + gyro[1] * gyro[1] + gyro[2] * gyro[2]);
        if (!m_primed) {
            std::copy(acc, acc + 3, m_average);
            m_primed = true;
        }
        float dx = acc[0] - m_average[0], dy = acc[1] - m_average[1], dz = acc[2] - m_average[2];
        float change = std::sqrt(dx * dx + dy * dy + dz * dz);
        for (int axis = 0; axis < 3; ++axis)
            m_average[axis] += (acc[axis] - m_average[axis]) * kFollow;
        if (turn > kTurnRate || change > kAccelChange) {
            m_turn = std::max(m_turn, turn);
            m_change = std::max(m_change, change);
            return ++m_run == kSamples;
        }
        m_run = 0;
        m_turn = m_change = 0;
        return false;
    }

    // The most of each in the run that woke it, for the log.
    float turn() const { return m_turn; }
    float change() const { return m_change; }

private:
    bool m_primed { false };
    float m_average[3] { };
    int m_run { 0 };
    float m_turn { 0 };
    float m_change { 0 };
};

// A random place for something w by h inside a screen's safe area, never partly outside it and never
// within half its own size of the last place. Seeded, so a test gets the same places each run.
class IdlePlacer {
public:
    explicit IdlePlacer(uint32_t seed)
        : m_state(seed ? seed : 0x9e3779b9u)
    {
    }

    IdleRect next(const IdleRect& safe, int width, int height, const IdleRect* last)
    {
        width = std::min(width, safe.width);
        height = std::min(height, safe.height);
        int roomX = safe.width - width;
        int roomY = safe.height - height;
        IdleRect best { safe.x, safe.y, width, height };
        double bestApart = -1;
        for (int tries = 0; tries < 16; ++tries) {
            IdleRect place { safe.x + (roomX ? static_cast<int>(random() % (roomX + 1)) : 0),
                safe.y + (roomY ? static_cast<int>(random() % (roomY + 1)) : 0), width, height };
            if (!last)
                return place;
            double apart = std::hypot(place.x - last->x, place.y - last->y);
            if (apart >= std::max(width, height) / 2.0)
                return place;
            if (apart > bestApart) {
                bestApart = apart;
                best = place;
            }
        }
        return best;
    }

private:
    uint32_t random()
    {
        m_state ^= m_state << 13;
        m_state ^= m_state >> 17;
        m_state ^= m_state << 5;
        return m_state;
    }

    uint32_t m_state;
};

// What the Spotify ConnectU page says is playing, for its card.
struct IdleCard {
    std::string title;
    std::string artist;
    std::string album;
    std::string artUrl;

    bool operator==(const IdleCard& other) const
    {
        return title == other.title && artist == other.artist && album == other.album && artUrl == other.artUrl;
    }
};

enum class IdleState : uint8_t {
    Active,
    Screensaver,
};

// What the overlay draws now. Each screen's place is in that screen's pixels.
struct IdleScene {
    bool up { false };
    // What the asset's color gets multiplied by: the brightness times the fade.
    float alpha { 0 };
    IdleRect place[2];
    // The card version to draw.
    uint32_t card { 0 };
    // Goes up whenever anything above changes, so a frame with the same one can draw nothing.
    uint32_t serial { 0 };
};

class IdleManager {
public:
    static constexpr int kTV = 0;
    static constexpr int kGamePad = 1;
    static constexpr float kBrightness = 0.7f;
    // Each fade, in or out.
    static constexpr double kFadeMs = 1000;
    // Wii Remote pointer moves under this, across the TV picture's width, are a hand's tremor.
    static constexpr float kPointerMove = 0.01f;
    // A stick past this is being pushed.
    static constexpr float kStickPush = 0.3f;
    // How long a page's keepAwake(true) can keep the screensaver away past when it would have come.
    static constexpr double kKeepAwakeMostMs = 30 * 60 * 1000.0;
    static constexpr double kVideoPollMs = 500;
    // The stick emulation bits of VPADStatus::hold, which a stick sets past about half way.
    static constexpr uint32_t kStickBits = 0x7f800000;

    struct Hooks {
        // Milliseconds from any fixed point.
        std::function<double()> now;
        std::function<void(const std::string&)> log;
        // The players ScreenWake knows of, read every kVideoPollMs.
        std::function<std::vector<IdlePlayer>()> players;
    };

    // One GamePad sample as the reader got it.
    struct GamePad {
        uint32_t hold { 0 };
        bool touched { false };
        float sticks[4] { };
        float gyro[3] { };
        float acc[3] { };
    };

    IdleManager(IdleSettings settings, Hooks hooks, uint32_t seed = 1)
        : m_settings(settings)
        , m_hooks(std::move(hooks))
        , m_placer(seed)
    {
        m_screens[kTV] = { 1280, 720 };
        m_screens[kGamePad] = { 854, 480 };
        m_lastActivity = time();
        say(m_settings.line());
    }

    const IdleSettings& settings() const { return m_settings; }

    // The size of each screen, from which its safe area (5 percent in from each edge) comes.
    void setScreen(int screen, int width, int height)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_screens[screen] = { width, height };
    }

    // What the screensaver shows on each screen: width share of the screen's width, at aspect
    // (width over height). Before the first one, a quarter of the width and square.
    void setAsset(float aspect, float widthShare)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_aspect = aspect > 0 ? aspect : 1;
        m_widthShare = std::clamp(widthShare, 0.05f, 0.9f);
    }

    static IdleRect safeArea(int width, int height)
    {
        int marginX = width / 20;
        int marginY = height / 20;
        return { marginX, marginY, width - 2 * marginX, height - 2 * marginY };
    }

    // User input. A press or a touch that ends the screensaver is the GamePad's to swallow, which
    // gamePad() does; this ends it either way.
    void activity(IdleInput input)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        wake(input);
    }

    // A command from the phone: a play, pause, skip or seek. Activity only with phoneWakes.
    void phoneCommand()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        if (m_settings.phoneWakes)
            wake(IdleInput::Phone);
    }

    // Every GamePad sample, on the thread that reads it. True takes it from the keyboard and the
    // app: the press or touch that woke the screensaver, and the samples after it until every
    // button, the sticks and the screen are let go. Motion wakes it without taking anything.
    bool gamePad(const GamePad& sample)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        uint32_t pressed = sample.hold & ~m_lastHold;
        m_lastHold = sample.hold;
        bool stickPushed = false;
        for (float value : sample.sticks)
            stickPushed = stickPushed || std::fabs(value) > kStickPush;
        bool touchDown = sample.touched && !m_lastTouched;
        m_lastTouched = sample.touched;
        bool moved = m_motion.feed(sample.gyro, sample.acc);

        if (m_swallowing) {
            if (!sample.hold && !sample.touched && !stickPushed)
                m_swallowing = false;
            if (m_state == IdleState::Active)
                m_lastActivity = time();
            return true;
        }
        bool up = m_state == IdleState::Screensaver;
        if (touchDown)
            wake(IdleInput::Touch);
        else if (pressed & ~kStickBits)
            wake(IdleInput::Button);
        else if ((pressed & kStickBits) || stickPushed)
            wake(IdleInput::Stick);
        else if (moved) {
            if (up) {
                char line[96];
                snprintf(line, sizeof(line), " (%.2f turns a second, %.2f g)", m_motion.turn(), m_motion.change());
                m_wakeDetail = line;
            }
            wake(IdleInput::Motion);
            return false;
        } else
            return false;
        if (!up)
            return false;
        m_swallowing = sample.hold || sample.touched || stickPushed;
        return true;
    }

    // A Wii Remote press, scroll or pointer move, with the pointer at x, y from 0 to 1 across the TV
    // picture. A move counts once it's kPointerMove from where the last counted one was.
    void wiimotePress()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        wake(IdleInput::Wiimote);
    }

    void wiimotePointer(float x, float y)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        if (m_pointerSeen && std::hypot(x - m_pointerX, y - m_pointerY) < kPointerMove)
            return;
        bool first = !m_pointerSeen;
        m_pointerSeen = true;
        m_pointerX = x;
        m_pointerY = y;
        if (!first)
            wake(IdleInput::Pointer);
    }

    // ProcUI gave the foreground to HOME, and took it back. Both end the screensaver, and the time
    // away counts as activity.
    void homeReleased()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        wake(IdleInput::Home);
        m_home = true;
    }

    void homeAcquired()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_home = false;
        m_lastActivity = time();
    }

    // The page's hold. True when it took: a hold keeps the screensaver from coming on, for at most
    // kKeepAwakeMostMs past when it would have, whatever the page asks after that. It never ends a
    // screensaver that is up.
    void keepAwake(bool on)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        if (on == m_kept)
            return;
        m_kept = on;
        say(on ? "idle: page keeps awake" : "idle: page lets go");
    }

    // Whether audio plays, for IDLE_APD=keep. The Connect app says so for its own player; audio
    // elements come in with the players.
    void setAudioPlaying(bool playing)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_audioPlaying = playing;
    }

    // The card's content. A new one never wakes anything; while the screensaver is up it fades over
    // to it in place.
    void setCard(const IdleCard& card)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        if (card == m_card && m_cardVersion)
            return;
        m_card = card;
        ++m_cardVersion;
        say("idle: card now \"" + card.title + "\"");
    }

    IdleCard card(uint32_t& version) const
    {
        std::lock_guard<std::mutex> locker(m_lock);
        version = m_cardVersion;
        return m_card;
    }

    // Once a frame, from the thread that draws.
    void tick()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        double now = time();
        if (now - m_lastVideoPoll >= kVideoPollMs || m_lastVideoPoll < 0) {
            m_lastVideoPoll = now;
            pollVideos(now);
        }
        if (!m_settings.on || m_home)
            return;
        if (m_state == IdleState::Active) {
            double due = m_lastActivity + m_settings.screensaverSeconds * 1000;
            if (m_kept && now < due + kKeepAwakeMostMs)
                return;
            if (now >= due)
                startScreensaver(now);
            return;
        }
        advance(now);
    }

    IdleState state() const
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_state;
    }

    // Goes up at every change of state(), for the page's event.
    uint32_t changes() const
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_changes;
    }

    IdleScene scene() const
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_scene;
    }

    // With IDLE_APD=keep, while the screensaver shows and audio plays.
    bool holdApd() const
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_settings.keepApd && m_state == IdleState::Screensaver && (m_audioPlaying || m_audioPlayer);
    }

private:
    enum class Phase : uint8_t {
        FadingIn,
        Shown,
        FadingOut,
    };

    struct Size {
        int width;
        int height;
    };

    double time() const { return m_hooks.now ? m_hooks.now() : 0; }

    void say(const std::string& line)
    {
        if (m_hooks.log)
            m_hooks.log(line);
    }

    // Under m_lock.
    void wake(IdleInput input)
    {
        m_lastActivity = time();
        if (m_state != IdleState::Screensaver)
            return;
        m_state = IdleState::Active;
        ++m_changes;
        m_cardFade = false;
        m_shownCard = m_cardVersion;
        m_scene.up = false;
        m_scene.alpha = 0;
        ++m_scene.serial;
        say(std::string("idle: woke by ") + idleInputName(input) + m_wakeDetail);
        m_wakeDetail.clear();
    }

    void pollVideos(double now)
    {
        if (!m_hooks.players)
            return;
        auto players = m_hooks.players();
        auto check = IdleVideoCheck::of(players);
        m_audioPlayer = false;
        for (auto& player : players)
            m_audioPlayer = m_audioPlayer || (player.audioOnly && player.state == IdlePlayer::State::Playing);
        for (auto& stuck : check.stuck) {
            if (m_stuckSaid.insert({ stuck.substr(0, stuck.find(' ')), true }).second)
                say("idle: video " + stuck + ", counts as stopped");
        }
        if (check.stuck.empty())
            m_stuckSaid.clear();
        // Said once a player: a pause, a stall or a seek and the same player again says nothing new.
        if (!check.held)
            return;
        if (m_heldBy != check.who) {
            m_heldBy = check.who;
            say("idle: held off by video " + check.who);
        }
        m_lastActivity = now;
        if (m_state == IdleState::Screensaver) {
            m_state = IdleState::Active;
            ++m_changes;
            m_scene.up = false;
            m_scene.alpha = 0;
            ++m_scene.serial;
            say("idle: woke by video " + check.who);
        }
    }

    Size assetSize(int screen) const
    {
        int width = std::max(1, static_cast<int>(m_screens[screen].width * m_widthShare));
        int height = std::max(1, static_cast<int>(width / m_aspect));
        return { width, height };
    }

    void place(bool first)
    {
        for (int screen : { kTV, kGamePad }) {
            IdleRect safe = safeArea(m_screens[screen].width, m_screens[screen].height);
            Size size = assetSize(screen);
            m_scene.place[screen] = m_placer.next(safe, size.width, size.height, first ? nullptr : &m_scene.place[screen]);
        }
    }

    std::string where() const
    {
        char text[96];
        snprintf(text, sizeof(text), "%d,%d on the TV, %d,%d on the GamePad", m_scene.place[kTV].x, m_scene.place[kTV].y,
            m_scene.place[kGamePad].x, m_scene.place[kGamePad].y);
        return text;
    }

    void startScreensaver(double now)
    {
        m_state = IdleState::Screensaver;
        ++m_changes;
        m_shownCard = m_cardVersion;
        m_cardFade = false;
        place(true);
        m_scene.up = true;
        m_scene.card = m_shownCard;
        m_lastMove = now;
        startFade(Phase::FadingIn);
        setAlpha(0);
        say("idle: screensaver on at " + where());
    }

    void startFade(Phase phase)
    {
        m_phase = phase;
        m_phaseStart = time();
    }

    void setAlpha(float alpha)
    {
        if (alpha == m_scene.alpha)
            return;
        m_scene.alpha = alpha;
        ++m_scene.serial;
    }

    void advance(double now)
    {
        double into = now - m_phaseStart;
        switch (m_phase) {
        case Phase::FadingIn:
            if (into >= kFadeMs) {
                m_phase = Phase::Shown;
                setAlpha(kBrightness);
            } else
                setAlpha(kBrightness * static_cast<float>(into / kFadeMs));
            return;
        case Phase::Shown:
            if (now - m_lastMove >= m_settings.moveSeconds * 1000 - kFadeMs)
                startFade(Phase::FadingOut);
            else if (m_shownCard != m_cardVersion) {
                m_cardFade = true;
                startFade(Phase::FadingOut);
            }
            return;
        case Phase::FadingOut:
            if (into < kFadeMs) {
                setAlpha(kBrightness * static_cast<float>(1 - into / kFadeMs));
                return;
            }
            setAlpha(0);
            m_shownCard = m_cardVersion;
            m_scene.card = m_shownCard;
            if (m_cardFade)
                m_cardFade = false;
            else {
                place(false);
                m_lastMove = now;
                say("idle: moved to " + where());
            }
            ++m_scene.serial;
            startFade(Phase::FadingIn);
            return;
        }
    }

    mutable std::mutex m_lock;
    IdleSettings m_settings;
    Hooks m_hooks;
    IdlePlacer m_placer;
    IdleMotion m_motion;
    Size m_screens[2] { };
    float m_aspect { 1 };
    float m_widthShare { 0.25f };
    IdleState m_state { IdleState::Active };
    uint32_t m_changes { 0 };
    double m_lastActivity { 0 };
    double m_lastVideoPoll { -1 };
    double m_lastMove { 0 };
    Phase m_phase { Phase::Shown };
    double m_phaseStart { 0 };
    IdleScene m_scene;
    uint32_t m_lastHold { 0 };
    bool m_lastTouched { false };
    bool m_swallowing { false };
    bool m_pointerSeen { false };
    float m_pointerX { 0 };
    float m_pointerY { 0 };
    bool m_home { false };
    bool m_kept { false };
    bool m_audioPlaying { false };
    bool m_audioPlayer { false };
    IdleCard m_card;
    uint32_t m_cardVersion { 0 };
    uint32_t m_shownCard { 0 };
    bool m_cardFade { false };
    std::string m_heldBy;
    std::map<std::string, bool> m_stuckSaid;
    std::string m_wakeDetail;
};

} // namespace Present
