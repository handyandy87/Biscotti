// The GamePad read on a thread of its own every 8 ms in VPAD's tight mode, with every press, release
// and touch kept in order for the thread that drives the page. That thread can be busy for a second
// at a time, and a press that goes down and up between two of its own reads would never reach the
// page. This way it arrives late but arrives.
//
// GamePadEdges and GamePadFeed are the part that turns samples into events, with nothing of the
// console's in it. Touch goes through GamePadTouch.h's track first, so the page gets filtered points
// at their own times and a lift carries the stylus's speed.
//
// GAMEPAD_TIGHT=0 in env.txt (or VPAD_TIGHT=0) reads in loose mode instead, once a frame from the
// screen's thread. Loose mode keeps only the latest buttons, so a press that goes down and up between
// two reads is gone, and only the newest touch sample. Tight mode keeps each of the last 16 samples'
// own.
//
// Provisional.

#pragma once

#include "GamePadTouch.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <vector>

struct VPADStatus;

namespace Present {

class Screen;

struct GamePadEvent {
    enum class Kind {
        Press,
        Release,
        // A button setRepeat names, held long enough to go again.
        Repeat,
        TouchDown,
        TouchMove,
        TouchUp,
    };
    Kind kind { Kind::Press };
    // One of VPADStatus::hold's bits, for the button kinds.
    uint32_t button { 0 };
    // Where on the GamePad's 854x480 screen, for the touch kinds.
    int x { 0 };
    int y { 0 };
    // The time base's ticks when the sample was taken, as near as the reader can tell.
    int64_t time { 0 };
    // For TouchUp, the stylus's speed as it lifted, in GamePad pixels a 60 Hz frame. 0 when it
    // sat still before lifting or the touch was taken away.
    float speedX { 0 };
    float speedY { 0 };
    // A Wii Remote's or Pro Controller's press in the GamePad's bits, not the GamePad's own.
    bool remote { false };
};

// queue cut to most events when it's over. TouchMoves go first, oldest first, but the newest one
// stays so a drag still ends where the stylus is, then Repeats. A press, release, TouchDown and
// TouchUp never go, so the page never sees an Up whose Down was lost. If only those are left the
// queue stays over most. Returns how many events went.
inline size_t trimEvents(std::vector<GamePadEvent>& queue, size_t most)
{
    if (queue.size() <= most)
        return 0;
    size_t excess = queue.size() - most;
    size_t newestMove = queue.size();
    for (size_t i = queue.size(); i-- > 0;) {
        if (queue[i].kind == GamePadEvent::Kind::TouchMove) {
            newestMove = i;
            break;
        }
    }
    std::vector<bool> drop(queue.size(), false);
    size_t dropped = 0;
    for (size_t i = 0; i < queue.size() && dropped < excess; ++i) {
        if (queue[i].kind == GamePadEvent::Kind::TouchMove && i != newestMove) {
            drop[i] = true;
            ++dropped;
        }
    }
    for (size_t i = 0; i < queue.size() && dropped < excess; ++i) {
        if (queue[i].kind == GamePadEvent::Kind::Repeat) {
            drop[i] = true;
            ++dropped;
        }
    }
    if (newestMove < queue.size() && dropped < excess) {
        drop[newestMove] = true;
        ++dropped;
    }
    if (!dropped)
        return 0;
    size_t kept = 0;
    for (size_t i = 0; i < queue.size(); ++i) {
        if (!drop[i])
            queue[kept++] = queue[i];
    }
    queue.resize(kept);
    return dropped;
}

class GamePadEdges {
public:
    // The buttons in buttons go again once held for delay, then every period, in ticks, but only
    // while nothing of theirs is still waiting in the queue, so a busy page never gets a pile of
    // them to run past what the player meant.
    void setRepeat(uint32_t buttons, int64_t delay, int64_t period)
    {
        m_repeatButtons = buttons;
        m_delay = delay;
        m_period = period;
    }

    // A sample's buttons at now. What changed since the last one goes on the end of queue. While
    // blocked, the keyboard has the GamePad: the sample's presses and repeats don't count, and a
    // button the page saw go down still gets its release.
    void feedButtons(uint32_t hold, bool blocked, int64_t now, std::vector<GamePadEvent>& queue)
    {
        uint32_t released = m_hold & ~hold;
        uint32_t pressed = hold & ~m_hold;
        for (int bit = 0; bit < 32; ++bit) {
            uint32_t mask = 1u << bit;
            if ((released & mask) && (m_announced & mask)) {
                queue.push_back({ GamePadEvent::Kind::Release, mask, 0, 0, now });
                m_announced &= ~mask;
            }
            if (blocked)
                continue;
            if (pressed & mask) {
                queue.push_back({ GamePadEvent::Kind::Press, mask, 0, 0, now });
                m_announced |= mask;
                m_down[bit] = m_repeated[bit] = now;
            } else if ((hold & m_repeatButtons & m_announced & mask) && now - m_down[bit] >= m_delay
                && now - m_repeated[bit] >= m_period && !waiting(queue, mask)) {
                queue.push_back({ GamePadEvent::Kind::Repeat, mask, 0, 0, now });
                m_repeated[bit] = now;
            }
        }
        m_hold = hold;
    }

    // What the touch track made of a sample, at its own time. A move replaces a move still waiting
    // at the end of queue, and one that lands on the same pixel goes nowhere.
    void feedTouch(const TouchOut& touch, std::vector<GamePadEvent>& queue)
    {
        int x = static_cast<int>(std::lround(touch.x));
        int y = static_cast<int>(std::lround(touch.y));
        switch (touch.kind) {
        case TouchOut::Kind::Down:
            queue.push_back({ GamePadEvent::Kind::TouchDown, 0, x, y, touch.stamp });
            m_touching = true;
            break;
        case TouchOut::Kind::Move:
            if (m_touching && (x != m_x || y != m_y)) {
                GamePadEvent move { GamePadEvent::Kind::TouchMove, 0, x, y, touch.stamp };
                if (!queue.empty() && queue.back().kind == GamePadEvent::Kind::TouchMove)
                    queue.back() = move;
                else
                    queue.push_back(move);
            }
            break;
        case TouchOut::Kind::Up:
            if (m_touching) {
                GamePadEvent up { GamePadEvent::Kind::TouchUp, 0, m_x, m_y, touch.stamp };
                up.speedX = static_cast<float>(touch.speed.x);
                up.speedY = static_cast<float>(touch.speed.y);
                queue.push_back(up);
            }
            m_touching = false;
            return;
        }
        m_x = x;
        m_y = y;
    }

    // The buttons held in the last sample fed.
    uint32_t hold() const { return m_hold; }

private:
    static bool waiting(const std::vector<GamePadEvent>& queue, uint32_t button)
    {
        for (auto& event : queue) {
            if (event.button == button)
                return true;
        }
        return false;
    }

    uint32_t m_hold { 0 };
    // The buttons whose press went out and whose release hasn't yet.
    uint32_t m_announced { 0 };
    uint32_t m_repeatButtons { 0 };
    int64_t m_delay { 0 };
    int64_t m_period { 0 };
    // When each button went down and last went again, by bit.
    int64_t m_down[32] { };
    int64_t m_repeated[32] { };
    bool m_touching { false };
    int m_x { 0 };
    int m_y { 0 };
};

// One of VPADRead's samples as the edges take it.
struct GamePadSample {
    uint32_t hold { 0 };
    // What VPAD says went down and up with this sample, only to count where it and hold disagree.
    uint32_t trigger { 0 };
    uint32_t release { 0 };
    // VPAD's own touched, and VPADTouchData's validity bits and point at 854x480.
    bool touched { false };
    int x { 0 };
    int y { 0 };
    // Whether the keyboard took this one.
    bool blocked { false };
    uint16_t validity { 0 };
};

// What one reader of the GamePad has seen since the last log line.
struct GamePadCounts {
    // The most VPADRead hands back, in tight mode.
    static constexpr int kMostSamples = 16;
    static constexpr int kNoSamples = -1;

    // A VPADRead at now that returned count samples with error. Nothing new since the last read is
    // routine, not an error.
    void read(int count, int error, int64_t now)
    {
        ++reads;
        if (lastRead && now - lastRead > worstGap)
            worstGap = now - lastRead;
        lastRead = now;
        if (error == kNoSamples || (!error && count <= 0))
            ++empty;
        else if (error) {
            ++errors;
            lastError = error;
        } else {
            samples += count;
            if (count >= kMostSamples)
                ++full;
        }
    }

    // Zero for the next line, but the next gap still runs from the last read.
    void restart()
    {
        int64_t last = lastRead;
        *this = { };
        lastRead = last;
    }

    uint32_t reads { 0 };
    uint32_t samples { 0 };
    // Reads that came back with all 16, when older samples may have gone before they were read.
    uint32_t full { 0 };
    uint32_t empty { 0 };
    uint32_t presses { 0 };
    uint32_t releases { 0 };
    // Samples whose trigger or release isn't what hold against the one before says.
    uint32_t mismatches { 0 };
    uint32_t errors { 0 };
    // Samples with the screen touched.
    uint32_t touched { 0 };
    int lastError { 0 };
    int64_t worstGap { 0 };
    int64_t lastRead { 0 };
};

// Everything that turns one reader's samples into events.
struct GamePadFeed {
    GamePadEdges edges;
    TouchTrack track;
    // Ticks between two of the panel's samples, and ticks in a ms, for each sample's own time.
    int64_t spacing { 0 };
    double ticksPerMs { 1 };
    // The last sample's time, so the next one's comes after it whatever the spacing guessed.
    int64_t lastTime { 0 };
    // The track's output for one sample, kept to save allocating.
    std::vector<TouchOut> touches;
};

// count samples as VPADRead leaves them, newest first, to the feed oldest first. The newest was
// taken at now and each older one spacing before it.
inline void feedNewestFirst(GamePadFeed& feed, const GamePadSample* samples, int count, int64_t now,
    std::vector<GamePadEvent>& queue, GamePadCounts& counts)
{
    // Samples that would go at or before the last read's newest are spread evenly after it instead.
    int64_t step = feed.spacing;
    int64_t oldest = now - (count - 1) * step;
    if (feed.lastTime && count > 1 && oldest <= feed.lastTime && now > feed.lastTime + 1) {
        oldest = feed.lastTime + 1;
        step = (now - oldest) / (count - 1);
    }
    for (int i = count - 1; i >= 0; --i) {
        auto& sample = samples[i];
        int64_t time = i ? oldest + (count - 1 - i) * step : now;
        if (feed.lastTime && time <= feed.lastTime)
            time = feed.lastTime + 1;
        feed.lastTime = time;

        uint32_t before = feed.edges.hold();
        if (sample.trigger != (sample.hold & ~before) || sample.release != (before & ~sample.hold))
            ++counts.mismatches;
        size_t end = queue.size();
        feed.edges.feedButtons(sample.hold, sample.blocked, time, queue);
        for (size_t event = end; event < queue.size(); ++event) {
            if (queue[event].kind == GamePadEvent::Kind::Press)
                ++counts.presses;
            else if (queue[event].kind == GamePadEvent::Kind::Release)
                ++counts.releases;
        }

        feed.touches.clear();
        double ms = time / feed.ticksPerMs;
        if (sample.blocked)
            feed.track.cancel(ms, time, feed.touches);
        else
            feed.track.feed({ ms, time, sample.touched, sample.validity, sample.x, sample.y }, feed.touches);
        for (auto& touch : feed.touches)
            feed.edges.feedTouch(touch, queue);
        if (sample.touched && !sample.blocked)
            ++counts.touched;
    }
}

class GamePadInput {
public:
    // With a screen, its keyboard gets every sample first, and while it's up the page gets none.
    // Without one, the keyboard is the caller's, through status().
    explicit GamePadInput(Screen*);
    // Stops the tight mode reader and puts VPAD back in loose mode.
    ~GamePadInput();

    // As GamePadEdges::setRepeat, from any thread.
    void setRepeat(uint32_t buttons, int64_t delay, int64_t period);

    // From any thread once env.txt is read: the GAMEPAD_ switches. In tight mode the next poll hands
    // the reading to a thread of its own, and poll does nothing after that, so VPAD only ever has
    // the one reader.
    void useSwitches();

    // On the screen's thread, once a frame.
    void poll();

    // On the page's thread: everything since the last call, oldest first, onto the end of events.
    void take(std::vector<GamePadEvent>& events);

    // Whether take() has anything waiting. Any thread.
    bool pending();

    // The newest sample read, for an app that reads the buttons and sticks itself: its trigger and
    // release carry every press and release since the last call. False before the first read and
    // while the GamePad is gone.
    bool status(VPADStatus&);
    // Whether the last read found a GamePad: false before the first read and while it's gone. It
    // takes no presses, unlike status(). Any thread.
    bool connected();

    // Up to most of the last TouchTrack::kRingSize touched samples, raw and filtered with their
    // times, oldest first, into out. How many it gave. A sample's serial tells a caller which it has
    // seen.
    int recentTouches(TouchPoint* out, int most);

private:
    enum class Mode {
        Loose,
        TightAsked,
        Tight,
    };

    static int readerMain(int, const char**);
    void startReader();
    void readTight();
    void keepStatus(const VPADStatus&);
    void countTouches(int touched, int64_t now, const char* mode);
    void logCounts(const char* mode, int64_t now);

    Screen* m_screen;
    std::mutex m_lock;
    GamePadFeed m_feed;
    std::vector<GamePadEvent> m_queue;
    // The newest sample for status(), under m_lock.
    struct Latest;
    Latest* m_latest;
    // Only the thread that reads VPAD touches these.
    GamePadCounts m_counts;
    int64_t m_lineStart { 0 };
    // For the touch line: reads and samples while touched since it was last written.
    uint32_t m_touchReads { 0 };
    uint32_t m_touchSamples { 0 };
    int64_t m_touchLineStart { 0 };
    int64_t m_touchLineAt { 0 };
    // Loads and stores only, between the thread that sets it and poll.
    std::atomic<Mode> m_mode { Mode::Loose };
    std::atomic<bool> m_quitting { false };
    struct Reader;
    Reader* m_reader { nullptr };
};

} // namespace Present
