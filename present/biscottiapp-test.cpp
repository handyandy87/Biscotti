// Biscotti::App against a stand-in ProcUI: the order of the hooks, the release and acquire, the writer's
// nudge at release, the bounded flush and the legacy switch, a release with the writer stuck, the
// page's exit request, a failed start, a failed engine start that shows its reason and holds it before
// the Menu, and the log it opens.

#include "BiscottiApp.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace {

std::vector<std::string> events;
int failures = 0;

void expect(bool ok, const char* what)
{
    if (!ok) {
        fprintf(stderr, "biscottiapp-test: FAIL %s\n", what);
        ++failures;
    }
}

bool has(const std::string& event) { return std::find(events.begin(), events.end(), event) != events.end(); }

// Where first comes in the record, or -1.
long at(const std::string& event)
{
    auto found = std::find(events.begin(), events.end(), event);
    return found == events.end() ? -1 : found - events.begin();
}

bool startsWithAny(const std::string& prefix)
{
    return std::any_of(events.begin(), events.end(), [&](const std::string& event) { return !event.rfind(prefix, 0); });
}

} // namespace

// What BiscottiLog.h calls, recorded in place of log.txt.
extern "C" {
void wiiu_diag_start(const char*, const char* directory) { events.push_back(std::string("log open ") + directory); }
void wiiu_diag_stop(void) { events.push_back("log closed"); }
void wiiu_diag_vline(int, const char*, va_list) { }
}

namespace {

// ProcUI as the console runs it: a release calls the release callbacks highest priority first,
// SYSLaunchMenu releases and then ends the loop, and a scripted pass can release, acquire or exit.
struct StandIn {
    std::multimap<uint32_t, std::function<void()>, std::greater<uint32_t>> releases;
    std::multimap<uint32_t, std::function<void()>, std::greater<uint32_t>> acquires;
    std::map<unsigned, std::string> script;
    unsigned pass = 0;
    bool menuAsked = false;
    bool exiting = false;
    const char* loop = nullptr;
    const char* flushMs = nullptr;
    const char* forceStartFail = nullptr;
    // A writer that never finishes its pass.
    bool writerStuck = false;
    uint64_t clock = 0;

    void release()
    {
        for (auto& [priority, callback] : releases)
            callback();
    }
    void acquire()
    {
        for (auto& [priority, callback] : acquires)
            callback();
    }

    Biscotti::AppPlatform platform()
    {
        Biscotti::AppPlatform platform;
        platform.init = [] { events.push_back("procui init"); };
        platform.running = [this] {
            ++pass;
            clock += 16;
            if (exiting)
                return false;
            if (menuAsked) {
                release();
                exiting = true;
                return false;
            }
            auto step = script.find(pass);
            if (step != script.end()) {
                if (step->second == "release")
                    release();
                else if (step->second == "acquire")
                    acquire();
                else if (step->second == "exit") {
                    release();
                    exiting = true;
                    return false;
                }
            }
            return true;
        };
        platform.shutdown = [] { events.push_back("procui shutdown"); };
        platform.onForeground = [this](bool acquire, uint32_t priority, std::function<void()> callback) {
            (acquire ? acquires : releases).emplace(priority, std::move(callback));
        };
        platform.launchMenu = [this] {
            events.push_back("launch menu");
            menuAsked = true;
        };
        platform.nudgeWriter = [] { events.push_back("writer nudged"); };
        platform.flushWriterFor = [this](unsigned ms) {
            if (writerStuck) {
                clock += ms;
                return false;
            }
            events.push_back("writer flushed");
            return true;
        };
        platform.writerState = [this] {
            Biscotti::WriterState state;
            if (writerStuck) {
                state.busy = "cookies";
                state.jobMs = 4000;
                state.steps = 7;
                state.passesStarted = 5;
                state.passesDone = 4;
            }
            return state;
        };
        platform.milliseconds = [this] { return clock; };
        platform.sleepMs = [this](unsigned ms) { clock += ms; };
        platform.getenv = [this](const char* name) -> const char* {
            if (!strcmp(name, "BISCOTTI_APP_LOOP"))
                return loop;
            if (!strcmp(name, "BISCOTTI_APP_FORCE_START_FAIL"))
                return forceStartFail;
            return !strcmp(name, "BISCOTTI_APP_FLUSH_MS") ? flushMs : nullptr;
        };
        platform.log = [](const std::string& line) { events.push_back(line); };
        return platform;
    }
};

Biscotti::AppHooks recordingHooks(Biscotti::App*& app, bool startOk = true)
{
    Biscotti::AppHooks hooks;
    hooks.start = [startOk] {
        events.push_back("hook start");
        return startOk;
    };
    hooks.frame = [&app] {
        events.push_back("hook frame");
        // The page asks to leave at the third frame, from the frame hook as the engine thread would.
        if (app && app->frames() == 2)
            app->requestExit();
    };
    hooks.pageLoaded = [] { events.push_back("hook page loaded"); };
    hooks.suspend = [&app] { events.push_back(app && !app->foreground() ? "hook suspend, background" : "hook suspend"); };
    hooks.resume = [&app] { events.push_back(app && app->foreground() ? "hook resume, foreground" : "hook resume"); };
    hooks.exit = [] { events.push_back("hook exit"); };
    return hooks;
}

void homeAndBack()
{
    events.clear();
    StandIn standIn;
    standIn.script = { { 2, "release" }, { 3, "acquire" } };
    Biscotti::App* app = nullptr;
    Biscotti::App made("biscottiapp-test", recordingHooks(app), "/sd/wiiu/biscottiapp-test", standIn.platform());
    app = &made;
    app->pageLoaded();
    expect(app->run() == 0, "run returns 0");

    expect(at("procui init") == 0, "ProcUI first");
    expect(at("log open /sd/wiiu/biscottiapp-test") > at("procui init"), "log opens after ProcUI");
    expect(has("app: biscottiapp-test starting, ProcUI up"), "starting line");
    expect(at("hook start") > at("log open /sd/wiiu/biscottiapp-test"), "start after the log");
    expect(startsWithAny("app: started in "), "started line");
    expect(at("hook page loaded") > at("app: page loaded"), "page loaded line, then the hook");
    expect(at("hook page loaded") < at("hook frame"), "page loaded comes at the pass it was asked");

    // HOME: release at 100 says suspend, the nudge at 90 after it, then acquire.
    long suspended = at("app: suspend: HOME has the foreground");
    long hook = at("hook suspend, background");
    long nudged = at("writer nudged");
    expect(has("app: release: SD card writer nudge, no wait"), "boot line names the release path");
    expect(at("app: release: suspend starting") < suspended, "step line before the suspend");
    expect(suspended >= 0 && hook > suspended, "suspend hook after its line, with foreground() false");
    expect(at("app: release: suspend done in 0 ms") > hook, "suspend step done line");
    expect(nudged > hook, "writer nudged after the suspend hook");
    expect(at("app: suspend: SD card writer nudged, passes started 0 done 0, busy with idle") < nudged, "nudge line");
    expect(at("app: release: done in 0 ms") > nudged, "release done line");
    expect(!has("writer flushed"), "no flush by default");
    expect(at("hook resume, foreground") > at("app: resume: back in the foreground"), "resume hook with foreground() true");
    expect(app->takeForeground() == std::optional<bool>(false), "engine thread gets the release");
    expect(app->takeForeground() == std::optional<bool>(true), "then the acquire");
    expect(app->takeForeground() == std::optional<bool>(false), "then the exit's release");
    expect(!app->takeForeground(), "then nothing");

    // The page's exit: one menu request, which releases, flushes and ends the loop.
    expect(std::count(events.begin(), events.end(), "launch menu") == 1, "one menu request");
    expect(at("app: exit: asking ProcUI for the Wii U Menu") < at("launch menu"), "exit line before the menu");
    expect(std::count(events.begin(), events.end(), "writer nudged") == 2, "the exit's release nudges too");
    expect(has("app: exit: loop ended after 4 frames, stopping the app"), "loop ended line with frames");
    long exited = at("hook exit");
    expect(exited > at("app: exit: loop ended after 4 frames, stopping the app"), "exit hook after the loop");
    expect(at("app: exit: app stopped in 0 ms") > exited, "stopped line after the exit hook");
    expect(at("app: biscottiapp-test closed") < at("log closed"), "closed line before the log closes");
    expect(at("log closed") < at("procui shutdown"), "ProcUI shuts down last");
    expect(events.back() == "procui shutdown", "nothing after ProcUI's shutdown");
}

void legacyLeavesFlushOut()
{
    events.clear();
    StandIn standIn;
    standIn.script = { { 2, "release" }, { 3, "acquire" }, { 5, "exit" } };
    standIn.loop = "legacy";
    Biscotti::App* app = nullptr;
    Biscotti::AppHooks hooks = recordingHooks(app);
    hooks.frame = [] { events.push_back("hook frame"); };
    Biscotti::App made("biscottiapp-test", hooks, { }, standIn.platform());
    app = &made;
    made.run();
    expect(!has("writer flushed") && !has("writer nudged"), "legacy: nothing for the writer");
    expect(has("app: release: nothing for the SD card writer (BISCOTTI_APP_LOOP=legacy)"), "legacy: boot line");
    expect(std::count(events.begin(), events.end(), "app: suspend: no SD card flush (BISCOTTI_APP_LOOP=legacy)") == 2,
        "legacy: a line at each release");
    expect(has("hook suspend, background") && has("hook resume, foreground"), "legacy: hooks still come");
    expect(!startsWithAny("log "), "no log directory, no log opened or closed");
    expect(!has("launch menu"), "HOME's close needs no menu request");
    expect(at("hook exit") > 0 && events.back() == "procui shutdown", "legacy: exit order kept");
}

// A release with every shared part at its priority and a writer that never finishes a pass: the
// nudge doesn't wait, and the opt-in flush gives up at its bound and says so.
void stuckWriterRelease()
{
    for (const char* flushMs : { (const char*)nullptr, "9999", "40" }) {
        events.clear();
        StandIn standIn;
        standIn.writerStuck = true;
        standIn.flushMs = flushMs;
        standIn.script = { { 2, "release" }, { 3, "acquire" }, { 4, "exit" } };
        for (uint32_t priority : { 120u, 115u, 110u, 105u, 100u })
            standIn.releases.emplace(priority, [priority, &standIn] {
                // The decoder at 110 takes its whole 2000 ms.
                if (priority == 110)
                    standIn.clock += 2000;
                events.push_back("callback " + std::to_string(priority));
            });
        std::string handed;
        Biscotti::AppHooks hooks;
        hooks.released = [&handed](const std::string& lines) { handed = lines; };
        Biscotti::App made("biscottiapp-test", hooks, { }, standIn.platform());
        uint64_t before = standIn.clock;
        made.run();
        expect(at("callback 120") < at("callback 100") && at("callback 100") < at("app: release: SD card writer starting"),
            "stuck: the shared parts run first, the writer last");
        expect(events.back() == "procui shutdown", "stuck: the release finishes and the loop ends");
        if (!flushMs) {
            expect(has("writer nudged"), "stuck: nudged");
            expect(has("app: suspend: SD card writer nudged, passes started 5 done 4, busy with cookies for 4000 ms"),
                "stuck: nudge line names the job");
            expect(has("app: release: done in 0 ms"), "stuck: the nudge takes no time");
            expect(handed.find("SD card writer nudged") != std::string::npos, "stuck: the release's lines reach the hook");
            expect(standIn.clock - before < 4200, "stuck: two releases cost the decoder's time and no more");
        } else {
            unsigned bound = !strcmp(flushMs, "40") ? 40 : Biscotti::kFlushLimitMs;
            std::string line = "app: suspend: SD card writer flush gave up after " + std::to_string(bound)
                + " ms, busy with cookies for 4000 ms, step 7, passes started 5 done 4";
            expect(std::count(events.begin(), events.end(), line) == 2, "stuck: the flush gives up at its bound, twice");
            expect(has("app: release: done in " + std::to_string(bound) + " ms"), "stuck: release done at the bound");
            expect(has("app: release: SD card writer flush up to " + std::to_string(bound) + " ms (BISCOTTI_APP_FLUSH_MS)"),
                "stuck: boot line names the bound");
            expect(handed.find("app: release: SD card writer starting") != std::string::npos, "stuck: lines handed before the flush");
            expect(!has("writer nudged"), "stuck: a flush, not a nudge");
        }
    }
    expect(Biscotti::appFlushMs(nullptr) == 0 && Biscotti::appFlushMs("") == 0 && Biscotti::appFlushMs("120") == 120
            && Biscotti::appFlushMs("501") == 500 && Biscotti::appFlushMs("-1") == 0 && Biscotti::appFlushMs("fast") == 0,
        "flush switch values");
}

void failedStart()
{
    events.clear();
    StandIn standIn;
    Biscotti::App* app = nullptr;
    Biscotti::App made("biscottiapp-test", recordingHooks(app, false), { }, standIn.platform());
    app = &made;
    made.run();
    expect(has("app: start failed, back to the Wii U Menu"), "failed start line");
    expect(at("launch menu") > at("hook start"), "menu after the failed start");
    expect(!has("hook frame"), "no frames after a failed start");
    expect(at("hook exit") > at("launch menu"), "exit hook still runs");
    expect(has("app: exit: loop ended after 0 frames, stopping the app"), "zero frames");
    expect(events.back() == "procui shutdown", "ProcUI shuts down last");
}

// What the start hook hands checkStart: a screen that records what it was told and a frame that
// counts passes.
struct StartScreen {
    unsigned frames = 0;
    unsigned shown = 0;
    std::string headline, reason, hint;
    Biscotti::StartFailure failure(const char* why, bool withFrame = true)
    {
        Biscotti::StartFailure made;
        made.reason = why;
        made.show = [this](const std::string& h, const std::string& r, const std::string& i) {
            ++shown;
            headline = h;
            reason = r;
            hint = i;
            events.push_back("notice shown");
        };
        if (withFrame)
            made.frame = [this] { ++frames; };
        return made;
    }
};

// The engine's start failed: the reason goes on the screens and stays about 10 s, the hook returns
// false, and the app asks for the Menu after it.
void engineStartFails()
{
    events.clear();
    StandIn standIn;
    StartScreen screens;
    bool result = true;
    Biscotti::AppHooks hooks;
    Biscotti::App* app = nullptr;
    hooks.start = [&] {
        events.push_back("hook start");
        result = app->checkStart(false, screens.failure("no memory for the stack"));
        return result;
    };
    Biscotti::App made("biscottiapp-test", hooks, { }, standIn.platform());
    app = &made;
    made.run();
    expect(!result, "a failed start returns false");
    expect(screens.shown == 1, "the notice is drawn once");
    expect(screens.headline == "Couldn't start the engine.", "headline");
    expect(screens.reason == "no memory for the stack", "the real reason");
    expect(screens.hint == "Press HOME and try again.", "hint");
    expect(screens.frames * 16 >= Biscotti::kStartFailureHoldMs - 64 && screens.frames * 16 <= Biscotti::kStartFailureHoldMs + 64, "held about 10 s");
    expect(startsWithAny("app: couldn't start the engine: no memory for the stack, showing it for 10 s"), "the reason is logged");
    expect(at("launch menu") > at("notice shown"), "the menu comes after the notice");
    expect(has("app: start failed, back to the Wii U Menu"), "the failed start path runs");
    expect(!has("hook frame"), "no loop after it");
    expect(standIn.menuAsked, "the Menu was asked for");
    expect(events.back() == "procui shutdown", "ProcUI shuts down last");
}

// A start that worked and no switch: nothing shown, nothing held.
void engineStartWorks()
{
    events.clear();
    StandIn standIn;
    StartScreen screens;
    Biscotti::App made("biscottiapp-test", { }, { }, standIn.platform());
    expect(made.checkStart(true, screens.failure("unused")), "a start that worked returns true");
    expect(screens.shown == 0 && screens.frames == 0, "nothing drawn");
    expect(standIn.pass == 0, "ProcUI isn't polled");
    expect(!startsWithAny("app: couldn't"), "nothing logged");
}

// BISCOTTI_APP_FORCE_START_FAIL=1 fails a start that worked and says why; other values leave it.
void forcedStartFail()
{
    events.clear();
    StandIn standIn;
    StartScreen screens;
    standIn.forceStartFail = "1";
    Biscotti::App made("biscottiapp-test", { }, { }, standIn.platform());
    expect(!made.checkStart(true, screens.failure("unused")), "forced");
    expect(screens.shown == 1 && screens.reason == "BISCOTTI_APP_FORCE_START_FAIL=1", "the forced reason");
    expect(screens.frames * 16 >= Biscotti::kStartFailureHoldMs - 64, "forced hold");
    expect(Biscotti::startFailForced("1") && !Biscotti::startFailForced("0") && !Biscotti::startFailForced("") && !Biscotti::startFailForced("yes")
            && !Biscotti::startFailForced(nullptr),
        "switch values");
    events.clear();
    StandIn other;
    other.forceStartFail = "0";
    Biscotti::App unforced("biscottiapp-test", { }, { }, other.platform());
    expect(unforced.checkStart(true, screens.failure("unused")), "0 leaves it alone");
}

// ProcUI ending the loop during the hold (HOME, then exit) cuts it short, and no frame hook sleeps.
void startFailHoldEnds()
{
    events.clear();
    StandIn standIn;
    StartScreen screens;
    standIn.script[5] = "exit";
    Biscotti::App made("biscottiapp-test", { }, { }, standIn.platform());
    expect(!made.checkStart(false, screens.failure("x")), "returns false when ProcUI ends");
    expect(screens.frames < 6, "cut short by ProcUI");
    events.clear();
    StandIn quiet;
    StartScreen none;
    Biscotti::App sleeping("biscottiapp-test", { }, { }, quiet.platform());
    expect(!sleeping.checkStart(false, none.failure("x", false)), "returns false with no frame");
    expect(quiet.clock >= Biscotti::kStartFailureHoldMs, "slept through the hold");
    // A platform with no running() holds nothing.
    Biscotti::AppPlatform bare;
    expect(!Biscotti::checkStart(false, none.failure("x"), bare), "bare platform returns false");
}

// A loop with no frame hook has nothing that waits for vsync, so each pass sleeps instead of spinning.
void noFrameHookSleeps()
{
    events.clear();
    StandIn standIn;
    standIn.script = { { 5, "exit" } };
    Biscotti::AppPlatform platform = standIn.platform();
    unsigned slept = 0;
    auto sleepMs = platform.sleepMs;
    platform.sleepMs = [&slept, sleepMs](unsigned ms) {
        ++slept;
        sleepMs(ms);
    };
    Biscotti::App made("biscottiapp-test", { }, { }, platform);
    made.run();
    expect(made.frames() == 4 && slept == 4, "a pass with no frame hook sleeps");
}

void noPlatformEndsAtOnce()
{
    events.clear();
    Biscotti::AppHooks hooks;
    bool exited = false;
    hooks.exit = [&] { exited = true; };
    Biscotti::App made("biscottiapp-test", hooks, { }, Biscotti::AppPlatform { });
    expect(made.run() == 0 && exited, "an empty platform runs no loop and still exits");
}

// The profile hangs off the App: profile.txt in the log directory turns it on, the platform's log
// and clock reach it, and one still sampling at exit is called out.
void profileOnTheApp()
{
    events.clear();
    StandIn standIn;
    Biscotti::AppPlatform platform = standIn.platform();
    platform.profile.readLines = [](const std::string& path, std::vector<std::string>& lines) {
        events.push_back("read " + path);
        lines = { "frames=1\n" };
        return true;
    };
    platform.profile.start = [](uint32_t, uint32_t, const char* const volatile*) { return true; };
    platform.profile.stop = [] { events.push_back("profile stop"); };
    platform.profile.write = [](const std::string& path, std::string& summary) {
        events.push_back("profile write " + path);
        summary = "profile: written";
        return true;
    };
    const char* const volatile step = "frame";
    Biscotti::App* app = nullptr;
    Biscotti::AppHooks hooks = recordingHooks(app);
    hooks.frame = [&app, &step] {
        if (app->frames() == 0)
            app->profile().begin(&step);
        else if (app->frames() == 1)
            app->profile().frame(1, 0);
        else if (app->frames() == 2)
            app->requestExit();
    };
    Biscotti::App made("biscottiapp-test", hooks, "/sd/wiiu/biscottiapp-test", platform);
    app = &made;
    made.run();
    expect(has("read /sd/wiiu/biscottiapp-test/profile.txt"), "profile.txt is read from the log directory");
    expect(startsWithAny("profile: sampling every 500 us to frame 1"), "begin line goes through the app's log");
    expect(has("profile write /sd/wiiu/biscottiapp-test/profile.bin") && has("profile: written"), "frame limit writes");
    expect(!startsWithAny("app: exit: the profile is still sampling"), "finished profile, no warning");

    events.clear();
    StandIn again2;
    platform = again2.platform();
    platform.profile.readLines = [](const std::string&, std::vector<std::string>& lines) {
        lines = { };
        return true;
    };
    platform.profile.start = [](uint32_t, uint32_t, const char* const volatile*) { return true; };
    const char* const volatile again = "frame";
    Biscotti::App* second = nullptr;
    hooks.frame = [&second, &again] {
        if (second->frames() == 0)
            second->profile().begin(&again);
        else
            second->requestExit();
    };
    Biscotti::App left("biscottiapp-test", hooks, "/sd/wiiu/biscottiapp-test", platform);
    second = &left;
    left.run();
    expect(startsWithAny("app: exit: the profile is still sampling"), "a profile left running is called out");

    events.clear();
    StandIn plain;
    plain.script = { { 3, "exit" } };
    Biscotti::App quiet("biscottiapp-test", Biscotti::AppHooks { }, "/sd/wiiu/biscottiapp-test", plain.platform());
    quiet.run();
    expect(!quiet.profile().active() && !startsWithAny("profile"), "no backend, no profile lines");
}

} // namespace

int main()
{
    expect(Biscotti::appLoopLegacy("legacy") && !Biscotti::appLoopLegacy("shared") && !Biscotti::appLoopLegacy(nullptr), "switch values");
    homeAndBack();
    legacyLeavesFlushOut();
    stuckWriterRelease();
    failedStart();
    engineStartFails();
    engineStartWorks();
    forcedStartFail();
    startFailHoldEnds();
    noFrameHookSleeps();
    noPlatformEndsAtOnce();
    profileOnTheApp();
    if (failures) {
        fprintf(stderr, "biscottiapp-test: %d failed\n", failures);
        return 1;
    }
    printf("biscottiapp-test: ok\n");
    return 0;
}
