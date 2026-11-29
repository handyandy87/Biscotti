// Tells the system what the videos are doing, the way the stock browser does. Each player reports
// its state, and every 500 ms a poll decides: while one is preparing, playing, buffering or
// seeking, auto power-down goes to its video mode (1 h by default, 4 h in video mode) and neither
// screen dims; once none of them is and one has been paused for more than 20 frames, has ended
// or has failed, video mode ends and both screens may dim again (one 5 minute timer for both, the
// TV to about 25 percent and the GamePad to about 30). A player going away, releaseAll() and the
// destructor end video mode too, so every start has an end. HOME makes no calls of its own.
//
// The shared one calls coreinit's IMStartAPDVideoMode and IMEndAPDVideoMode, the AVM's
// AVMEnableTVDimming and AVMEnableDRCDimming, and IMDisableDim then IMEnableDim to restart the
// dim timer, each only while IMIsAPDEnabled or IMIsDimEnabled says the setting is on. It never
// calls IMDisableAPD. MEDIA_KEEP_SCREEN_ON=0 or PLAYER_KEEP_AWAKE=0 in the environment turns the
// shared one off: it counts and logs but never calls the system.

#pragma once

#include "Thread.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#ifdef __WIIU__
#include <coreinit/energysaver.h>
// In libcoreinit's and libavm's stubs, left out of wut's headers.
extern "C" IMError IMEndAPDVideoMode();
extern "C" int32_t AVMEnableTVDimming(BOOL);
extern "C" int32_t AVMEnableDRCDimming(BOOL);
#endif

namespace Media {

enum class VideoState {
    Preparing,
    Playing,
    Buffering,
    Seeking,
    Paused,
    Ended,
    Failed,
};

class ScreenWake {
public:
    // Frames at the screen's 60 Hz, which the stock browser counts a pause in.
    static constexpr double kFrameMs = 1000.0 / 60;
    static constexpr int kPauseFrames = 20;
    static constexpr int kPollMs = 500;

    struct Hooks {
        // Unset means on.
        std::function<bool()> apdEnabled;
        std::function<bool()> dimEnabled;
        std::function<void()> startVideoMode;
        std::function<void()> endVideoMode;
        std::function<void(bool)> enableTVDimming;
        std::function<void(bool)> enableDRCDimming;
        // IMDisableDim then IMEnableDim.
        std::function<void()> restartDimTimer;
        // Milliseconds from any fixed point. Unset is the steady clock.
        std::function<double()> now;
        std::function<void(const std::string&)> log;
    };

    explicit ScreenWake(Hooks hooks, bool poller = false)
        : m_hooks(std::move(hooks))
        , m_poller(poller)
    {
    }

    ~ScreenWake()
    {
        {
            std::lock_guard<std::mutex> locker(m_lock);
            m_stop = true;
        }
        m_wake.notify_all();
        m_thread.join();
    }

    ScreenWake(const ScreenWake&) = delete;
    ScreenWake& operator=(const ScreenWake&) = delete;

    // who's state now. Saying what it already is keeps the time it has been in it.
    void report(const void* who, VideoState state)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        auto found = m_videos.find(who);
        if (found == m_videos.end())
            m_videos[who] = { state, time() };
        else if (found->second.state != state) {
            found->second.state = state;
            found->second.since = time();
        }
        startPoller();
    }

    // who's video, if it was going, is paused now. HOME does this to the videos it stops.
    void pauseActive(const void* who)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        auto found = m_videos.find(who);
        if (found == m_videos.end() || !active(found->second.state))
            return;
        found->second.state = VideoState::Paused;
        found->second.since = time();
    }

    // who's position now, from the status the page reads. A change is progress, which the idle
    // manager tells a stuck video from a playing one by.
    void progress(const void* who, double position)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        auto found = m_videos.find(who);
        if (found == m_videos.end() || found->second.position == position)
            return;
        found->second.position = position;
        found->second.moved = time();
    }

    // who plays sound alone, an <audio> element. It still counts for video mode.
    void markAudio(const void* who)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_audio.insert(who);
    }

    // Each player now, for the idle manager.
    struct Seen {
        const void* who;
        VideoState state;
        // In the state for, and since the position last changed, in ms; quietMs is negative when it
        // never changed.
        double stateMs;
        double quietMs;
        bool audio;
    };
    std::vector<Seen> seen() const
    {
        std::lock_guard<std::mutex> locker(m_lock);
        double now = time();
        std::vector<Seen> out;
        for (auto& entry : m_videos) {
            auto& video = entry.second;
            out.push_back({ entry.first, video.state, now - video.since, video.moved < 0 ? -1 : now - video.moved,
                m_audio.count(entry.first) > 0 });
        }
        return out;
    }

    // who has no video any more. Video mode ends at once when nothing else is active.
    void forget(const void* who)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_audio.erase(who);
        if (!m_videos.erase(who))
            return;
        if (!anyActive())
            end();
    }

    // The 500 ms poll. Public so the checks can run it on their own clock.
    void poll()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        if (anyActive()) {
            if (!m_started)
                start();
            applyDimming(false);
        } else if (m_started && anyIdle())
            end();
    }

    void releaseAll()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_videos.clear();
        m_audio.clear();
        end();
    }

    // Whether video mode is on.
    bool awake() const
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_started;
    }

    size_t count() const
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_videos.size();
    }

    // The one the Routers report to. Its log goes where setLog() says.
    static ScreenWake& shared()
    {
        static ScreenWake wake(systemHooks(), true);
        return wake;
    }

    // Whether the shared one calls the system, from MEDIA_KEEP_SCREEN_ON and PLAYER_KEEP_AWAKE.
    // Unset is on, and 0 in either turns it off.
    static bool keepScreenOn(const char* keepScreenOn, const char* keepAwake)
    {
        return !(keepScreenOn && !strcmp(keepScreenOn, "0")) && !(keepAwake && !strcmp(keepAwake, "0"));
    }

    // Set while the screensaver holds auto power-down off with IMDisableAPD, which it only does
    // when the setting is on. IMIsAPDEnabled says off then, so the shared one reads this first.
    static std::atomic<bool>& apdHeldElsewhere()
    {
        static std::atomic<bool> held { false };
        return held;
    }

    static void setLog(std::function<void(const std::string&)> log)
    {
        std::lock_guard<std::mutex> locker(logLock());
        sharedLog() = std::move(log);
    }

private:
    struct Video {
        VideoState state;
        double since;
        double position { -1 };
        // When the position last changed, -1 for never.
        double moved { -1 };
    };

    double time() const
    {
        if (m_hooks.now)
            return m_hooks.now();
        using namespace std::chrono;
        return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
    }

    static bool active(VideoState state)
    {
        return state == VideoState::Preparing || state == VideoState::Playing
            || state == VideoState::Buffering || state == VideoState::Seeking;
    }

    bool anyActive() const
    {
        for (auto& entry : m_videos) {
            if (active(entry.second.state))
                return true;
        }
        return false;
    }

    // Paused for more than 20 frames, ended or failed.
    bool anyIdle() const
    {
        double now = time();
        for (auto& entry : m_videos) {
            VideoState state = entry.second.state;
            if (state == VideoState::Ended || state == VideoState::Failed)
                return true;
            if (state == VideoState::Paused && now - entry.second.since > kPauseFrames * kFrameMs)
                return true;
        }
        return false;
    }

    bool apdEnabled() const { return !m_hooks.apdEnabled || m_hooks.apdEnabled(); }
    bool dimEnabled() const { return !m_hooks.dimEnabled || m_hooks.dimEnabled(); }

    // Neither screen dims while a video plays, both may when it doesn't. Only when it changes.
    void applyDimming(bool dim)
    {
        if (m_dimming == (dim ? 1 : 0))
            return;
        m_dimming = dim ? 1 : 0;
        if (!dimEnabled())
            return;
        if (m_hooks.enableTVDimming)
            m_hooks.enableTVDimming(dim);
        if (m_hooks.enableDRCDimming)
            m_hooks.enableDRCDimming(dim);
        if (m_hooks.restartDimTimer)
            m_hooks.restartDimTimer();
    }

    void start()
    {
        m_started = true;
        say(m_hooks.startVideoMode ? "screen wake: playing, video mode on" : "screen wake: playing, system calls off");
        if (apdEnabled() && m_hooks.startVideoMode) {
            m_hooks.startVideoMode();
            m_apd = true;
        }
    }

    void end()
    {
        if (!m_started)
            return;
        m_started = false;
        if (m_apd && m_hooks.endVideoMode)
            m_hooks.endVideoMode();
        m_apd = false;
        applyDimming(true);
        say(m_hooks.endVideoMode ? "screen wake: stopped, normal timers back" : "screen wake: stopped");
    }

    void say(const std::string& line)
    {
        if (m_hooks.log)
            m_hooks.log(line);
    }

    void startPoller()
    {
        if (!m_poller || m_thread.running())
            return;
        m_thread.start(64 * 1024, [this] { run(); }, placed("PROBE"), "Screen wake");
    }

    void run()
    {
        std::unique_lock<std::mutex> locker(m_lock);
        while (!m_stop) {
            m_wake.wait_for(locker, std::chrono::milliseconds(kPollMs), [this] { return m_stop; });
            if (m_stop)
                break;
            locker.unlock();
            poll();
            locker.lock();
        }
    }

    static std::function<void(const std::string&)>& sharedLog()
    {
        static std::function<void(const std::string&)> log;
        return log;
    }

    static std::mutex& logLock()
    {
        static std::mutex lock;
        return lock;
    }

    static Hooks systemHooks()
    {
        Hooks hooks;
        hooks.log = [](const std::string& line) {
            std::lock_guard<std::mutex> locker(logLock());
            if (sharedLog())
                sharedLog()(line);
        };
        if (!keepScreenOn(getenv("MEDIA_KEEP_SCREEN_ON"), getenv("PLAYER_KEEP_AWAKE")))
            return hooks;
#ifdef __WIIU__
        hooks.apdEnabled = [] {
            if (apdHeldElsewhere())
                return true;
            uint32_t on = 0;
            return IMIsAPDEnabled(&on) == 0 && on;
        };
        hooks.dimEnabled = [] {
            uint32_t on = 0;
            return IMIsDimEnabled(&on) == 0 && on;
        };
        hooks.startVideoMode = [] { IMStartAPDVideoMode(); };
        hooks.endVideoMode = [] { IMEndAPDVideoMode(); };
        hooks.enableTVDimming = [](bool on) { AVMEnableTVDimming(on); };
        hooks.enableDRCDimming = [](bool on) { AVMEnableDRCDimming(on); };
        hooks.restartDimTimer = [] {
            IMDisableDim();
            IMEnableDim();
        };
#endif
        return hooks;
    }

    mutable std::mutex m_lock;
    std::condition_variable m_wake;
    Hooks m_hooks;
    bool m_poller;
    bool m_stop { false };
    bool m_started { false };
    // Whether the system was told video mode began, which is what an end has to answer.
    bool m_apd { false };
    // -1 before the first change, then 0 for dimming off and 1 for on.
    int m_dimming { -1 };
    Thread m_thread;
    std::map<const void*, Video> m_videos;
    std::set<const void*> m_audio;
};

} // namespace Media
