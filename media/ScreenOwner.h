// The one <video> of a page that has the screen, the decoder and the hole, and when it changes
// hands. The engine's players and the Mac checks share it.
//
// A play() under a touch or a button press always gets it. A play() with none, from a script, a
// timer or WebKit carrying on with an element it still thinks is playing, gets it only while nobody
// has it or the one that has it is paused, so a video that gave it up can't take it back from one
// that plays. A load or a prepare gets it only while nobody has it; otherwise the video waits,
// parked, for a play(). The one that has it keeps it through a new source, and once it's gone the
// next ask gets it.
//
// A guard behind that: a hand-off asked for more than kMostPerSecond times inside a second means two
// videos are taking it from each other with nobody asking, since each hand-off unloads one source
// and loads the other and a person taps each one. It stays where it is then, with one log line,
// until a play() under a gesture comes a second or more after it began holding, or the one that has
// it goes. Asks while it holds don't push that second back.
// setGuard(false) turns the guard off, so every hand-off the rule allows goes through.
//
// Player has paused(), yieldScreen(), which parks it and pauses it, and screenTaken(), which loads
// it again where it was parked.

#pragma once

#include <cstdio>
#include <deque>
#include <functional>
#include <string>

namespace Media {

template<typename Player>
class ScreenOwner {
public:
    enum class Ask {
        GesturePlay,
        Play,
        // A load or a prepare.
        Load,
    };

    static constexpr unsigned kMostPerSecond = 4;
    static constexpr double kWindow = 1;

    using Log = std::function<void(const std::string&)>;

    explicit ScreenOwner(Log log = nullptr)
        : m_log(std::move(log))
    {
    }

    Player* current() const { return m_owner; }
    bool held() const { return m_held; }

    void setGuard(bool on)
    {
        m_guard = on;
        m_held = false;
        m_handOffs.clear();
    }

    // Whether player has the screen after this, now in seconds.
    bool take(Player& player, Ask ask, double now)
    {
        if (m_owner == &player)
            return true;
        if (m_owner) {
            if (ask == Ask::Load || (ask == Ask::Play && !m_owner->paused()))
                return false;
            if (!handOff(ask, now))
                return false;
            Player* previous = m_owner;
            m_owner = nullptr;
            previous->yieldScreen();
        }
        m_owner = &player;
        player.screenTaken();
        return true;
    }

    // player is going or lets its source go. It does its own parking.
    bool release(Player& player)
    {
        if (m_owner != &player)
            return false;
        m_owner = nullptr;
        m_held = false;
        m_handOffs.clear();
        return true;
    }

private:
    bool handOff(Ask ask, double now)
    {
        if (!m_guard)
            return true;
        if (m_held) {
            if (ask != Ask::GesturePlay || now - m_heldSince < kWindow)
                return false;
            m_held = false;
            m_handOffs.clear();
        }
        while (!m_handOffs.empty() && now - m_handOffs.front() >= kWindow)
            m_handOffs.pop_front();
        if (m_handOffs.size() >= kMostPerSecond) {
            m_held = true;
            m_heldSince = now;
            if (m_log) {
                char line[128];
                snprintf(line, sizeof(line), "the screen went back and forth %u times in a second between two videos, holding it",
                    static_cast<unsigned>(m_handOffs.size() + 1));
                m_log(line);
            }
            return false;
        }
        m_handOffs.push_back(now);
        return true;
    }

    Log m_log;
    Player* m_owner { nullptr };
    std::deque<double> m_handOffs;
    bool m_guard { true };
    bool m_held { false };
    double m_heldSince { 0 };
};

} // namespace Media
