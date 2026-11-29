// An app's lifecycle in one place: ProcUI's loop on the main thread, the HOME menu's release and
// acquire, the page's request to leave, and the order things stop in. The app fills in AppHooks
// and calls run() from main(); run() returns what main returns.
//
// Underneath it's wut's WHBProc loop, the one every app had, so HOME, the Homebrew Launcher's
// refusal of it, and ProcUI's draw-done handshake work as they did. On top:
// - Release and acquire queue for the engine thread (takeForeground()) and reach the hooks.
// - Release starts with the engine thread's save of the cookie jar and web storage, waited on up to
//   250 ms (BISCOTTI_APP_SAVE_MS, 0 turns it off, never past 1000), so what it hands the SD card
//   writer goes out with the nudge's pass. A save the bound cut off still runs when the engine
//   thread gets to it.
// - At release, after the screen and audio gave their parts back, the SD card writer gets a nudge:
//   it runs what's queued (the log, the cookie jar's and web storage's saves, syncs left for its
//   next pass) as soon as it can, and the release doesn't wait for it, since the writer can't
//   finish a pass while a release is under way. BISCOTTI_APP_FLUSH_MS=<n> waits for that pass
//   instead, up to n ms and never past 500, for measuring. BISCOTTI_APP_LOOP=legacy leaves the writer
//   alone.
//   Both are read at each release, so an env.txt read after run() starts still counts.
// - requestExit() from any thread asks ProcUI for the Wii U Menu once, from the main loop.
// - checkStart(), from the start hook where the engine's start can fail: on a failure it has the
//   app show a reason on both screens, holds it about 10 s while ProcUI keeps running, and returns
//   false so the hook returns false and run() goes to the Menu. BISCOTTI_APP_FORCE_START_FAIL=1 makes
//   it fail even when the start worked, for trying the screen on the console.
// - One "app:" log line per step.
//
// Includes nothing from WebKit. The console's ProcUI sits behind AppPlatform, so a Mac test runs
// the loop against a stand-in.
//
// Provisional.

#pragma once

#include "BiscottiLog.h"
#include "BiscottiProfile.h"
#include "BoundedWait.h"
#include "Foreground.h"
#include "StorageSave.h"

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <utility>

#ifdef __WIIU__
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <proc_ui/procui.h>
#include <sysapp/launch.h>
#include <whb/proc.h>
#include <wiiucompat.h>
#endif

namespace Biscotti {

// What an app does at each step. Every one may be left unset.
struct AppHooks {
    // On the main thread once ProcUI and the log are up. Make the screen, input and the engine
    // thread here. false means there's nothing to run: the app goes back to the Wii U Menu, and
    // exit still comes.
    std::function<bool()> start;
    // Each pass of the loop, on the main thread: input, the screen's frame (which waits for vsync).
    std::function<void()> frame;
    // A page finished loading. On the main thread, at the pass after pageLoaded() was called.
    std::function<void()> pageLoaded;
    // ProcUI's release for the HOME menu, before the writer's nudge, and its acquire coming back.
    // On ProcUI's callback while the main thread waits in it; cores 0 and 1 stop once release is done.
    std::function<void()> suspend;
    std::function<void()> resume;
    // After the loop ends, on the main thread, before the log closes and ProcUI shuts down. Stop
    // the engine thread here, after whatever holds the players' pictures and AX voices let go.
    std::function<void()> exit;
    // At the end of each release, on ProcUI's callback, with that release's lines so far. Whatever
    // it hands the SD card writer goes out with the nudge's pass.
    std::function<void(const std::string& lines)> released;
};

// The SD card writer as the release reports it.
struct WriterState {
    const char* busy { nullptr };
    uint32_t jobMs { 0 };
    uint32_t steps { 0 };
    uint64_t passesStarted { 0 };
    uint64_t passesDone { 0 };
};

// ProcUI and the rest of the console, as run() uses them.
struct AppPlatform {
    std::function<void()> init;
    // ProcUI's messages for this pass; false once it says exit.
    std::function<bool()> running;
    std::function<void()> shutdown;
    // A ProcUI release (acquire false) or acquire callback, kept for the process. Higher priorities
    // run first.
    std::function<void(bool acquire, uint32_t priority, std::function<void()> callback)> onForeground;
    std::function<void()> launchMenu;
    // Asks the SD card writer for a pass and returns at once.
    std::function<void()> nudgeWriter;
    // Waits up to ms for a pass of everything queued; false when it's still going.
    std::function<bool(unsigned ms)> flushWriterFor;
    std::function<WriterState()> writerState;
    // Asks the engine thread for its storage save and waits up to ms (StorageSave.h).
    std::function<StorageSave::Result(unsigned ms)> saveStorageFor;
    std::function<uint64_t()> milliseconds;
    std::function<void(unsigned)> sleepMs;
    std::function<const char*(const char*)> getenv;
    std::function<void(const std::string&)> log;
    // The profiler's backend; log and milliseconds above are filled in when it has none of its own.
    ProfileBackend profile;
};

// What checkStart() needs from the app to put a failed start on the screens.
struct StartFailure {
    // Why it failed, one line, empty for none. It goes to the log and under the headline.
    std::string reason;
    // Draws the three lines on both screens, from the main thread. Present::showNotice does.
    std::function<void(const std::string& headline, const std::string& reason, const std::string& hint)> show;
    // One frame of the screens, which waits for vsync. Unset, the hold sleeps between passes.
    std::function<void()> frame;
};

// How long a failed start's reason stays up.
constexpr unsigned kStartFailureHoldMs = 10000;

// BISCOTTI_APP_FORCE_START_FAIL: 1 fails the start. Anything else leaves it alone.
inline bool startFailForced(const char* value) { return value && !strcmp(value, "1"); }

// Where the shared parts register at release: the screen and input at 100, paint workers at 105,
// the decoder at 110 and the voices' early stop at 115. The storage save goes first, while the
// engine thread still has its screen and paint workers, and the writer's nudge goes last.
constexpr uint32_t kStorageSavePriority = 120;
constexpr uint32_t kForegroundPriority = 100;
constexpr uint32_t kFlushPriority = 90;
// The most BISCOTTI_APP_FLUSH_MS can hold a release for.
constexpr unsigned kFlushLimitMs = 500;

// BISCOTTI_APP_LOOP=legacy: nothing for the writer at release.
inline bool appLoopLegacy(const char* value) { return value && !strcmp(value, "legacy"); }

// BISCOTTI_APP_FLUSH_MS: 0 (the default, a nudge) up to kFlushLimitMs.
inline unsigned appFlushMs(const char* value)
{
    if (!value || !*value)
        return 0;
    // A sign or text is a typo, and the default is 0, not the wrapped number strtoul makes of "-1".
    char* end = nullptr;
    unsigned long ms = strtoul(value, &end, 10);
    if (end == value || *end || *value < '0' || *value > '9')
        return 0;
    return ms > kFlushLimitMs ? kFlushLimitMs : static_cast<unsigned>(ms);
}

// On the main thread with the screens up, where an engine's start can fail: started is whether it
// worked. true when it did. When it didn't, or BISCOTTI_APP_FORCE_START_FAIL=1, logs one line with
// the reason, draws it through failure.show, holds it for kStartFailureHoldMs (less if the
// platform's running() ends) and returns false, so the caller's start hook returns false and the
// app goes to the Menu. An app without a Biscotti::App passes a platform with only running,
// milliseconds, sleepMs, getenv and log.
inline bool checkStart(bool started, const StartFailure& failure, const AppPlatform& platform)
{
    bool forced = startFailForced(platform.getenv ? platform.getenv("BISCOTTI_APP_FORCE_START_FAIL") : nullptr);
    if (started && !forced)
        return true;
    std::string reason = started ? "BISCOTTI_APP_FORCE_START_FAIL=1" : failure.reason;
    if (platform.log)
        platform.log("app: couldn't start the engine" + (reason.empty() ? std::string() : ": " + reason) + ", showing it for "
            + std::to_string(kStartFailureHoldMs / 1000) + " s");
    if (failure.show)
        failure.show("Couldn't start the engine.", reason, "Press HOME and try again.");
    auto now = [&] { return platform.milliseconds ? platform.milliseconds() : uint64_t(0); };
    uint64_t held = now();
    while (platform.running && platform.running() && now() - held < kStartFailureHoldMs) {
        if (failure.frame)
            failure.frame();
        else if (platform.sleepMs)
            platform.sleepMs(16);
    }
    return false;
}

class App {
public:
    // name starts the log lines; logDirectory, when given, is where run() opens log.txt with
    // Biscotti::Log and closes it after exit. An app that opens its own log leaves it empty.
    App(std::string name, AppHooks hooks, std::string logDirectory = { }, AppPlatform platform = consolePlatform())
        : m_name(std::move(name))
        , m_logDirectory(std::move(logDirectory))
        , m_hooks(std::move(hooks))
        , m_platform(std::move(platform))
        , m_profile(m_logDirectory, profileBackend(m_platform))
    {
    }

    int run()
    {
        if (m_platform.init)
            m_platform.init();
        // ProcUI can't give a callback back, so these stay for the process, and the App has to
        // outlive ProcUI's shutdown.
        if (m_platform.onForeground) {
            m_platform.onForeground(false, kStorageSavePriority, [this] { storageAtRelease(); });
            m_platform.onForeground(false, kForegroundPriority, [this] { released(); });
            m_platform.onForeground(true, kForegroundPriority, [this] { acquired(); });
            m_platform.onForeground(false, kFlushPriority, [this] { writerAtRelease(); });
        }
        if (!m_logDirectory.empty())
            Biscotti::Log::start(m_name.c_str(), m_logDirectory.c_str());
        say("app: " + m_name + " starting, ProcUI up");

        bool started = !m_hooks.start || m_hooks.start();
        if (!started) {
            // With nothing to show anything on, it's back to the menu, and ProcUI says when to stop.
            say("app: start failed, back to the Wii U Menu");
            launchMenu();
            while (running())
                sleep(16);
        } else {
            say("app: started in " + std::to_string(now() - m_started) + " ms, loop running");
            say("app: release: " + releasePath());
            while (running()) {
                if (m_exitWanted.load() && !m_leaving) {
                    // ProcUI releases the foreground and then ends the loop.
                    m_leaving = true;
                    say("app: exit: asking ProcUI for the Wii U Menu");
                    launchMenu();
                }
                if (m_pageLoaded.exchange(false)) {
                    say("app: page loaded");
                    if (m_hooks.pageLoaded)
                        m_hooks.pageLoaded();
                }
                // With no frame hook nothing in the pass waits, so the pass does.
                if (m_hooks.frame)
                    m_hooks.frame();
                else
                    sleep(16);
                ++m_frames;
            }
        }

        if (m_profile.active())
            say("app: exit: the profile is still sampling, its thread has to call profile().finish()");
        say("app: exit: loop ended after " + std::to_string(m_frames) + " frames, stopping the app");
        uint64_t stopping = now();
        if (m_hooks.exit)
            m_hooks.exit();
        say("app: exit: app stopped in " + std::to_string(now() - stopping) + " ms");
        say("app: " + m_name + " closed");
        if (!m_logDirectory.empty())
            Biscotti::Log::stop();
        if (m_platform.shutdown)
            m_platform.shutdown();
        return 0;
    }

    // checkStart() below on this app's platform, for the start hook.
    bool checkStart(bool started, const StartFailure& failure) { return Biscotti::checkStart(started, failure, m_platform); }

    // Any thread. The page or the app wants to leave for the Wii U Menu.
    void requestExit() { m_exitWanted = true; }
    bool exitRequested() const { return m_exitWanted.load(); }
    // Any thread, usually the engine thread's load-finished callback.
    void pageLoaded() { m_pageLoaded = true; }
    // The engine thread: the oldest foreground change it hasn't taken, true for acquired.
    std::optional<bool> takeForeground() { return m_foregroundEvents.take(); }
    // Any thread. false between a release and its acquire.
    bool foreground() const { return m_foreground.load(); }
    uint64_t frames() const { return m_frames; }
    // The sampling profiler, on when profile.txt is in logDirectory (an app that opens its own log
    // names the folder with profile().setDirectory()). begin() from the thread to
    // follow, mark() and frame() as it works, finish() from the same thread (BiscottiProfile.h).
    ProfileSession& profile() { return m_profile; }

#ifdef __WIIU__
    static AppPlatform consolePlatform()
    {
        AppPlatform platform;
        platform.init = [] { WHBProcInit(); };
        platform.running = [] { return static_cast<bool>(WHBProcIsRunning()); };
        platform.shutdown = [] { WHBProcShutdown(); };
        platform.onForeground = [](bool acquire, uint32_t priority, std::function<void()> callback) {
            // Kept for the process, as ProcUI keeps the registration.
            auto* kept = new std::function<void()>(std::move(callback));
            ProcUIRegisterCallback(acquire ? PROCUI_CALLBACK_ACQUIRE : PROCUI_CALLBACK_RELEASE,
                [](void* context) -> uint32_t {
                    (*static_cast<std::function<void()>*>(context))();
                    return 0;
                },
                kept, priority);
        };
        platform.launchMenu = [] { SYSLaunchMenu(); };
        platform.nudgeWriter = [] { wiiu_writer_nudge(); };
        platform.flushWriterFor = [](unsigned ms) { return wiiu_writer_flush_for(ms) != 0; };
        platform.writerState = [] {
            WriterState state;
            state.busy = wiiu_writer_busy();
            state.jobMs = wiiu_writer_job_ms();
            state.steps = wiiu_writer_steps();
            wiiu_writer_passes(&state.passesStarted, &state.passesDone);
            return state;
        };
        platform.saveStorageFor = [](unsigned ms) {
            return storageSaveRequests().requestWithin(ms, Present::consoleMs, Present::consoleSleepOneMs);
        };
        platform.milliseconds = [] { return static_cast<uint64_t>(OSTicksToMilliseconds(OSGetSystemTime())); };
        platform.sleepMs = [](unsigned ms) { OSSleepTicks(OSMillisecondsToTicks(ms)); };
        platform.getenv = [](const char* name) -> const char* { return ::getenv(name); };
        platform.log = [](const std::string& line) { Biscotti::Log::info("%s", line.c_str()); };
        platform.profile = ProfileBackend::console();
        return platform;
    }
#else
    static AppPlatform consolePlatform() { return { }; }
#endif

private:
    static ProfileBackend profileBackend(const AppPlatform& platform)
    {
        ProfileBackend backend = platform.profile;
        if (!backend.log)
            backend.log = platform.log;
        if (!backend.milliseconds && platform.milliseconds)
            backend.milliseconds = [now = platform.milliseconds] { return static_cast<double>(now()); };
        return backend;
    }

    // The first of the release's callbacks to run starts its lines.
    void beginRelease()
    {
        if (m_inRelease)
            return;
        m_releaseLines.clear();
        m_inRelease = true;
    }

    // Never waits on the engine thread past BISCOTTI_APP_SAVE_MS, and never on the writer.
    void storageAtRelease()
    {
        beginRelease();
        unsigned ms = appSaveMs(getenv("BISCOTTI_APP_SAVE_MS"));
        if (!ms) {
            say("app: release: no storage save (BISCOTTI_APP_SAVE_MS=0)");
            return;
        }
        if (!m_platform.saveStorageFor)
            return;
        uint64_t start = now();
        StorageSave::Result result = m_platform.saveStorageFor(ms);
        say(storageSaveLine(result, now() - start));
    }

    void released()
    {
        beginRelease();
        m_releaseStart = now();
        say("app: release: suspend starting");
        m_foreground = false;
        m_foregroundEvents.released();
        say("app: suspend: HOME has the foreground");
        if (m_hooks.suspend)
            m_hooks.suspend();
        say("app: release: suspend done in " + std::to_string(now() - m_releaseStart) + " ms");
    }

    void acquired()
    {
        m_foregroundEvents.acquired();
        m_foreground = true;
        say("app: resume: back in the foreground");
        if (m_hooks.resume)
            m_hooks.resume();
    }

    const char* getenv(const char* name) const { return m_platform.getenv ? m_platform.getenv(name) : nullptr; }

    std::string releasePath() const
    {
        if (appLoopLegacy(getenv("BISCOTTI_APP_LOOP")))
            return "nothing for the SD card writer (BISCOTTI_APP_LOOP=legacy)";
        if (unsigned ms = appFlushMs(getenv("BISCOTTI_APP_FLUSH_MS")))
            return "SD card writer flush up to " + std::to_string(ms) + " ms (BISCOTTI_APP_FLUSH_MS)";
        return "SD card writer nudge, no wait";
    }

    std::string writerLine(bool withStep) const
    {
        WriterState state = m_platform.writerState ? m_platform.writerState() : WriterState { };
        std::string busy = state.busy ? std::string(state.busy) + " for " + std::to_string(state.jobMs) + " ms" : "idle";
        std::string passes = "passes started " + std::to_string(state.passesStarted) + " done " + std::to_string(state.passesDone);
        if (withStep)
            return "busy with " + busy + ", step " + std::to_string(state.steps) + ", " + passes;
        return passes + ", busy with " + busy;
    }

    // Never waits on the writer unless BISCOTTI_APP_FLUSH_MS asks, and then only up to its bound.
    void writerAtRelease()
    {
        uint64_t start = now();
        say("app: release: SD card writer starting");
        if (appLoopLegacy(getenv("BISCOTTI_APP_LOOP")))
            say("app: suspend: no SD card flush (BISCOTTI_APP_LOOP=legacy)");
        else if (unsigned ms = appFlushMs(getenv("BISCOTTI_APP_FLUSH_MS")); ms && m_platform.flushWriterFor) {
            recordRelease();
            if (m_platform.flushWriterFor(ms))
                say("app: suspend: SD card writer flushed in " + std::to_string(now() - start) + " ms");
            else
                say("app: suspend: SD card writer flush gave up after " + std::to_string(now() - start) + " ms, " + writerLine(true));
        } else if (m_platform.nudgeWriter) {
            say("app: suspend: SD card writer nudged, " + writerLine(false));
            recordRelease();
            m_platform.nudgeWriter();
        }
        say("app: release: done in " + std::to_string(now() - m_releaseStart) + " ms");
        m_inRelease = false;
    }

    // Hands the release's lines so far to the app before the writer's pass.
    void recordRelease()
    {
        if (m_hooks.released)
            m_hooks.released(m_releaseLines);
    }

    bool running() { return m_platform.running && m_platform.running(); }
    void launchMenu()
    {
        if (m_platform.launchMenu)
            m_platform.launchMenu();
    }
    void sleep(unsigned ms)
    {
        if (m_platform.sleepMs)
            m_platform.sleepMs(ms);
    }
    uint64_t now() const { return m_platform.milliseconds ? m_platform.milliseconds() : 0; }
    void say(const std::string& line)
    {
        if (m_inRelease)
            m_releaseLines += line + "\n";
        if (m_platform.log)
            m_platform.log(line);
    }

    std::string m_name;
    std::string m_logDirectory;
    AppHooks m_hooks;
    AppPlatform m_platform;
    ProfileSession m_profile;
    Present::ForegroundEvents m_foregroundEvents;
    std::atomic<bool> m_foreground { true };
    std::atomic<bool> m_exitWanted { false };
    std::atomic<bool> m_pageLoaded { false };
    bool m_leaving { false };
    // The release's lines, for AppHooks::released. Only ProcUI's callbacks touch them.
    bool m_inRelease { false };
    std::string m_releaseLines;
    uint64_t m_releaseStart { 0 };
    uint64_t m_frames { 0 };
    uint64_t m_started { now() };
};

} // namespace Biscotti
