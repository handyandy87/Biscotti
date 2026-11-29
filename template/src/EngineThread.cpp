// EngineThread.h's thread. Each loop, about 30 times a second, it takes the GamePad's presses and
// touches, takes the keyboard's answer, runs the engine, paints what changed of the page into the
// Screen's buffer and hands it over with the box the page leaves for video.

#include "EngineThread.h"

#include "BoundedWait.h"

#include "AppInfo.h"
#include "AppSounds.h"
#include "BiscottiBrowsing.h"
#include "BiscottiLog.h"
#include "ElementPlayers.h"
#include "ErrorPage.h"
#include "GamePadPage.h"
#include "Heartbeat.h"
#include "OutOfMemory.h"
#include "PageGestures.h"
#include "PageKeyboard.h"
#include "PageSounds.h"
#include "StoragePaths.h"
#include "TitleFiles.h"
#include "UiPage.h"

#include <coreinit/time.h>
#include <malloc.h>
#include <vpad/input.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <sys/stat.h>
#include <utility>
#include <vector>
#include <wiiucompat.h>

namespace App {

// No fs: in front: wut makes fs: the default device, and WebKit's path handling only takes a path
// as absolute when it starts with a slash.
const char* const kDataDir = "/vol/external01/wiiu/" APP_FOLDER;

namespace {

constexpr uint32_t kStackSize = 8 * 1024 * 1024;
// What stop() gives the thread to finish the engine's shutdown before it logs a line a second, up to
// Present::kExitHoldMs.
constexpr unsigned kStopMs = 5000;

// The page packed into the content. The first line of start.txt in the data folder takes its place,
// for a page served from a computer while it's being written.
const char* const kContentStart = "file:///vol/content/" APP_FOLDER "/index.html";
// The origin of the app's own page, which is the only one that gets window.wiiu.
const char* const kBridgeOrigin = "file://";
// A memory line this often.
constexpr double kMemoryPeriodMs = 10000;

double nowMs()
{
    return OSTicksToMicroseconds(OSGetSystemTime()) / 1000.0;
}

// Whether name is anything but off in the environment.
bool switchOn(const char* name)
{
    const char* value = getenv(name);
    return !value || strcmp(value, "off");
}

// An address as the log shows it: nothing after ? or #, where a search or a token goes.
std::string forLog(const std::string& url)
{
    size_t cut = url.find_first_of("?#");
    return cut == std::string::npos ? url : url.substr(0, cut) + url[cut] + "...";
}

// The first line of start.txt in the data folder, or the content's page without one.
std::string startURL(bool& fromFile)
{
    fromFile = false;
    std::string url = kContentStart;
    if (FILE* file = fopen((std::string(kDataDir) + "/start.txt").c_str(), "r")) {
        char line[1024];
        if (fgets(line, sizeof(line), file)) {
            std::string text = line;
            while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' '))
                text.pop_back();
            if (!text.empty()) {
                url = text;
                fromFile = true;
            }
        }
        fclose(file);
    }
    return url;
}

// What the content's page is told in its address: the app's version and where its files go, which
// a page can't ask the engine for.
std::string startQuery()
{
    std::string query = std::string("version=") + kAppVersion;
    if (auto paths = Biscotti::storagePaths(APP_FOLDER)) {
        query += "&folder=" + paths->appDirectory + "&data=" + paths->dataDirectory + "&cache=" + paths->cacheDirectory;
    }
    return query;
}

std::string errorPage(const std::string& url, const std::string& error, bool linkDown, const char* headline)
{
    Present::ErrorPageOptions options;
    options.app = APP_TITLE;
    options.address = forLog(url);
    options.reason = error;
    options.headline = headline;
    options.noNetwork = linkDown;
    return Present::errorPageHTML(options);
}

class Session {
public:
    Session(Present::Screen& screen, Present::GamePadInput& input, Biscotti::App& app, std::atomic<bool>& quitting,
        std::atomic<Present::VideoSource*>& videoSource)
        : m_screen(screen)
        , m_input(input)
        , m_app(app)
        , m_quitting(quitting)
        , m_videoSource(videoSource)
        , m_width(screen.pageWidth())
        , m_height(screen.pageHeight())
    {
    }

    void run();

private:
    Biscotti::ViewClient viewClient();
    Biscotti::TabClient tabClient();
    void loop();
    void applyInput();
    void applyForeground();
    void paint();
    void showError(const std::string& url, const std::string& error, const char* headline = APP_TITLE " couldn't start.");
    void logMemory(const char* when);

    Present::Screen& m_screen;
    Present::GamePadInput& m_input;
    Biscotti::App& m_app;
    std::atomic<bool>& m_quitting;
    std::atomic<Present::VideoSource*>& m_videoSource;
    int m_width;
    int m_height;
    Biscotti::Tab* m_tab { nullptr };
    double m_startTime { 0 };
    double m_loadStart { 0 };
    bool m_firstLoad { true };
    double m_memoryLogged { 0 };
    unsigned m_mostInUse { 0 };
    // A load that failed, for the loop to put the error page up in its place.
    std::string m_failedURL;
    std::string m_failedError;
    // The error page is up, for A and B and the page's own Try again.
    Present::ErrorState m_error;
    std::string m_startURL;
    // The buttons and sticks, through the framework's table.
    Present::GamePadPage m_pad;
    std::unique_ptr<Present::PageGestures<Biscotti::View>> m_gestures;
    // The page's text fields and the keyboard. After m_screen, which it holds.
    Present::PageKeyboard<Present::Screen, Biscotti::View, Biscotti::TextField> m_keyboard { m_screen,
        [](const std::string& line) { Biscotti::Log::info("%s", line.c_str()); } };
    std::vector<Present::GamePadEvent> m_events;
    std::vector<Present::Rect> m_changed;
    // The stock UI sounds for taps and keys, and window.wiiu.sound. Gone before shutdown, which stops
    // the audio.
    std::unique_ptr<Present::AppSounds> m_sounds;
    std::unique_ptr<Present::PageSounds> m_pageSounds;
};

void Session::run()
{
    m_startTime = nowMs();
    m_input.useSwitches();
    // A drag scrolls the page and a tap clicks it. After each lift the page gets a leave, so what a
    // touch hovered lets go.
    Present::PageGestures<Biscotti::View>::Options gestures;
    gestures.leaveAfterUp = true;
    gestures.log = [](const char* line) { Biscotti::Log::info("%s", line); };
    m_gestures = std::make_unique<Present::PageGestures<Biscotti::View>>(Present::GestureSettings::fromEnvironment(),
        OSTimerClockSpeed / 1000.0, gestures);
    mkdir((std::string(kDataDir) + "/data").c_str(), 0777);
    Biscotti::initialize(std::string(kDataDir) + "/data", "/vol/content/resources",
        [](const std::string& line) { Biscotti::Log::info("%s", line.c_str()); });
    // The memory guard stopping the page's script puts the error page up, and A starts over.
    Biscotti::setMemoryExhaustedHandler(Present::OutOfMemory::mark);
    Biscotti::setLanguages({ "en-US", "en" });
    Biscotti::Log::info("engine up in %.0f ms", nowMs() - m_startTime);

    // After initialize, which sets up the network and the console's audio the players use, and gone
    // before shutdown, which stops the audio.
    Media::PagePlayer::Options options;
    options.caFile = Biscotti::trustRootsFile();
    options.userAgent = Biscotti::defaultUserAgent();
    options.log = [](const std::string& line) { Biscotti::Log::info("media: %s", line.c_str()); };
    auto players = std::make_unique<Media::ElementPlayers>(std::move(options));
    Biscotti::setElementPlayers(players->factory(), players->slowestRate(), players->fastestRate());
    m_videoSource = &players->videoSource();
    {
        Present::TitleFiles title;
        Present::StdioAssetFiles packed("/vol/content/");
        m_sounds = std::make_unique<Present::AppSounds>();
        m_sounds->load(title, packed, APP_FOLDER, [](const std::string& line) { Biscotti::Log::info("%s", line.c_str()); });
        m_pageSounds = std::make_unique<Present::PageSounds>(*m_sounds);
    }
    {
        // The page paints straight into the screen's page buffer, which the GPU reads.
        Biscotti::Tab tab(m_width, m_height, viewClient(), tabClient(), m_screen.pagePixels(), m_screen.pageStride());
        m_tab = &tab;
        // Touches only while the GamePad shows the page.
        tab.view().setInput({ gamePadMirrors(), true, true });
        m_pad.attach(tab.view(), getenv, APP_FOLDER);
        m_pad.onKeyDown([this](Biscotti::Key key, bool used) {
            if (m_pageSounds)
                m_pageSounds->key(key, used);
        });
        if (m_sounds->on())
            tab.view().setSounds(m_pageSounds.get());
        bool fromFile = false;
        m_startURL = startURL(fromFile);
        // window.wiiu goes to the app's own page, the one packed into the content. A page from
        // start.txt comes from another origin and gets none, and so does the page with WEBAPP_BRIDGE=off.
        if (fromFile)
            Biscotti::Log::info("bridge: no window.wiiu for a start.txt page");
        else if (!switchOn("WEBAPP_BRIDGE"))
            Biscotti::Log::info("bridge: no window.wiiu, WEBAPP_BRIDGE=off");
        else {
            tab.view().setBridgeOrigins({ kBridgeOrigin });
            Biscotti::Log::info("bridge: window.wiiu for %s pages, WEBAPP_BRIDGE=off for none", kBridgeOrigin);
        }
        if (!fromFile)
            m_startURL = Present::withQuery(m_startURL, startQuery());
        Biscotti::Log::info("load: start page %s, %s", forLog(m_startURL).c_str(),
            fromFile ? "from start.txt" : "from the app's content, start.txt in the data folder for another");
        tab.view().load(m_startURL);
        loop();
        m_tab = nullptr;
    }
    // The main thread took the players' pictures off the screen before it asked this thread to
    // finish, and elements the collector hasn't gotten to yet let go of theirs here.
    Biscotti::setElementPlayers(nullptr);
    m_videoSource = nullptr;
    players.reset();
    m_pageSounds.reset();
    m_sounds.reset();
    Biscotti::shutdown();
}

Biscotti::ViewClient Session::viewClient()
{
    Biscotti::ViewClient client;
    client.loadStarted = [this] {
        m_loadStart = nowMs();
        if (m_error.loadStarted())
            Biscotti::Log::info("error: Try again from the page, loading");
    };
    client.loadFinished = [this] {
        Biscotti::Log::info("load: finished in %.0f ms%s, malloc in use %u KiB", nowMs() - m_loadStart,
            m_firstLoad ? ", the first since start" : "", static_cast<unsigned>(wiiu_malloc_in_use()) / 1024);
        if (m_firstLoad)
            Biscotti::Log::info("load: page up %.0f ms after start", nowMs() - m_startTime);
        m_firstLoad = false;
        m_app.pageLoaded();
    };
    client.urlChanged = [](const std::string& url) { Biscotti::Log::info("load: at %s", forLog(url).c_str()); };
    client.loadFailed = [](const std::string& url, const std::string& error) {
        Biscotti::Log::error("load: failed %s: %s", forLog(url).c_str(), error.c_str());
    };
    client.alert = [](const std::string& message) { Biscotti::Log::info("alert: %s", message.c_str()); };
    // The page's window.wiiu.exit(). The App asks ProcUI for the Menu, and the loop ends when ProcUI
    // says so.
    client.exitRequested = [this] {
        if (!m_app.exitRequested())
            Biscotti::Log::info("exit: the page asked to leave, back to the Wii U Menu");
        m_app.requestExit();
    };
    // What's in a field stays out of the log, since it can be a password.
    client.textFieldFocused = [this](const Biscotti::TextField& field) { m_keyboard.focused(field); };
    client.textFieldTapped = [this](const Biscotti::TextField& field) { m_keyboard.tapped(field); };
    client.textFieldBlurred = [this] { m_keyboard.blurred(); };
    return client;
}

Biscotti::TabClient Session::tabClient()
{
    Biscotti::TabClient client;
    // The error page loads from the loop, once the failed load is done with.
    client.pageFailed = [this](const std::string& url, const std::string& error, int) {
        Biscotti::Log::info("load: %s didn't load: %s", forLog(url).c_str(), error.c_str());
        m_failedURL = url;
        m_failedError = error;
    };
    client.certificateRejected = [this](const std::string& url, const std::string& host, const Biscotti::Certificate& certificate) {
        Biscotti::Log::info("load: %s's certificate didn't check out: %s", host.c_str(), certificate.errorText.c_str());
        m_failedURL = url;
        m_failedError = "The server's certificate didn't check out.";
    };
    // The app is one page, so a page that opens a window gets none.
    client.newWindow = [](const std::string& url) -> Biscotti::Tab* {
        Biscotti::Log::info("load: no window for %s", forLog(url).c_str());
        return nullptr;
    };
    return client;
}

void Session::loop()
{
    m_input.setRepeat(m_pad.repeatButtons(), OSMillisecondsToTicks(400), OSMillisecondsToTicks(80));
    m_memoryLogged = nowMs();
    logMemory("at start");
    // A pass that takes longer than HEARTBEAT_ENGINE_STALL_MS gets a record in log.txt.
    Present::Heartbeat::Pulse pulse = Present::Heartbeat::watch("Engine", Present::Heartbeat::engineStallMs());
    while (!m_quitting) {
        pulse.beat();
        double loopStart = nowMs();
        applyForeground();
        applyInput();
        m_keyboard.frame(m_tab->view());
        m_error.frame();
        Biscotti::iterate();
        if (Present::OutOfMemory::take())
            showError(m_startURL, Present::OutOfMemory::kText, APP_TITLE " stopped the page.");
        if (!m_failedURL.empty())
            showError(std::exchange(m_failedURL, { }), std::exchange(m_failedError, { }));
        paint();
        if (loopStart - m_memoryLogged >= kMemoryPeriodMs) {
            m_memoryLogged = loopStart;
            logMemory("every 10 s");
        }
        // About 30 times a second, 60 while a finger or a glide moves the page, and the rest of the
        // time goes to the main thread's frames.
        double spent = nowMs() - loopStart;
        int floor = m_gestures->loopFloorMs();
        OSSleepTicks(OSMillisecondsToTicks(spent < floor - 1 ? floor - static_cast<int>(spent) : 1));
    }
    Present::Heartbeat::remove();
}

// What the GamePad did since the last loop, in order, as the main thread read it at every frame.
void Session::applyInput()
{
    using Kind = Present::GamePadEvent::Kind;
    m_events.clear();
    m_input.take(m_events);
    auto& view = m_tab->view();
    // A touch lands on the page where the GamePad shows it, which is where the TV shows it too.
    Present::Rect shown = m_screen.pageRect(false);
    for (auto& event : m_events) {
        bool touch = event.kind == Kind::TouchDown || event.kind == Kind::TouchMove || event.kind == Kind::TouchUp;
        // The sound's hit test goes first, so it sees the page the finger landed on.
        if (touch && shown.width && shown.height) {
            int x = std::clamp((event.x - shown.x) * m_width / shown.width, 0, m_width - 1);
            int y = std::clamp((event.y - shown.y) * m_height / shown.height, 0, m_height - 1);
            if (event.kind == Kind::TouchDown)
                m_pageSounds->touchDown(view, x, y);
            else if (event.kind == Kind::TouchMove)
                m_pageSounds->touchMove(view, x, y);
            else
                m_pageSounds->touchUp(view, x, y);
        }
        if (m_gestures->apply(event, view, shown, m_width, m_height))
            continue;
        if (event.kind == Kind::Press && event.button == VPAD_BUTTON_A) {
            if (m_error.active()) {
                m_error.retry();
                Biscotti::Log::info("error: A, trying %s again", forLog(m_startURL).c_str());
                view.load(m_startURL);
                continue;
            }
            // A on the text field that has focus brings the keyboard back.
            if (m_keyboard.pressA(view))
                continue;
        }
        // B has nothing to go back to here, and only HOME or the Leave button leaves.
        if (event.kind == Kind::Press && event.button == VPAD_BUTTON_B && m_error.active()) {
            continue;
        }
        m_pad.button(view, event);
    }
    m_pad.sticks(view, m_input, nowMs());
    m_gestures->step(view, OSGetSystemTime());
}

// HOME coming up and going away, as Biscotti::App queued them. The page is marked hidden and
// visible, which fires visibilitychange. The players stop and start themselves from their own
// ProcUI callbacks.
void Session::applyForeground()
{
    while (auto foreground = m_app.takeForeground()) {
        bool pass = switchOn("WEBAPP_FOREGROUND");
        Biscotti::Log::info("foreground: %s, the page %s", *foreground ? "acquired" : "released",
            pass ? (*foreground ? "visible" : "hidden") : "left alone, WEBAPP_FOREGROUND=off");
        if (pass)
            m_tab->setVisible(*foreground);
    }
}

void Session::paint()
{
    auto& view = m_tab->view();
    // The main thread's frames skip copying the page while it's locked, and show the last one.
    m_screen.lockPage();
    m_changed.clear();
    view.paint([this](const uint32_t*, int, int x, int y, int width, int height) {
        m_changed.push_back({ x, y, width, height });
    });
    Present::Rect box;
    bool boxShown = view.videoRect(box.x, box.y, box.width, box.height);
    m_screen.unlockPage(m_changed, boxShown ? &box : nullptr, 0);
}

void Session::showError(const std::string& url, const std::string& error, const char* headline)
{
    m_error.show();
    bool linkDown = !Biscotti::linkUp();
    Biscotti::Log::info("load: error page%s", linkDown ? ", no network" : "");
    m_tab->view().loadErrorPage(errorPage(url, error, linkDown, headline), url);
}

// The heap as malloc sees it: what's in use now and the most since start, and what's free in what
// it has from sbrk.
void Session::logMemory(const char* when)
{
    unsigned inUse = static_cast<unsigned>(wiiu_malloc_in_use());
    unsigned arena = static_cast<unsigned>(wiiu_malloc_arena());
    m_mostInUse = std::max(m_mostInUse, inUse);
    Biscotti::Log::info("memory: %s, malloc in use %u KiB, the most %u KiB, %u KiB free of %u KiB", when, inUse / 1024,
        m_mostInUse / 1024, (arena > inUse ? arena - inUse : 0) / 1024, arena / 1024);
}

} // namespace

bool gamePadMirrors()
{
    return switchOn("WEBAPP_GAMEPAD");
}

// The content's env.txt holds the app's defaults and the SD card's is the viewer's. WEBAPP_GAMEPAD,
// WEBAPP_BRIDGE and WEBAPP_FOREGROUND are the app's own switches, and the engine's are in its
// env-switches page. Each line goes in the log.
void readEnvironment()
{
    wiiu_env_read("/vol/content/env.txt");
    wiiu_env_read((std::string(kDataDir) + "/env.txt").c_str());
}

EngineThread::EngineThread(Present::Screen& screen, Present::GamePadInput& input, Biscotti::App& app)
    : m_screen(screen)
    , m_input(input)
    , m_app(app)
{
}

EngineThread::~EngineThread()
{
    // A thread still running keeps its stack.
    if (stop())
        free(m_stack);
}

bool EngineThread::start()
{
    m_stack = memalign(16, kStackSize);
    if (!m_stack)
        return false;
    // An 8 MiB stack, since layout and script go deeper than the main thread's stack allows, and a
    // step under the main thread on its core. Cafe OS doesn't time-slice threads of the same
    // priority, so the main thread still gets in to answer HOME and put a frame up at every vsync.
    int core = 1, priority = 17;
    wiiu_thread_place("ENGINE", &core, &priority);
    m_started = OSCreateThread(&m_thread, threadMain, 0, reinterpret_cast<char*>(this), static_cast<uint8_t*>(m_stack) + kStackSize,
        kStackSize, priority, static_cast<OSThreadAttributes>(wiiu_thread_affinity(core)));
    if (!m_started)
        return false;
    OSSetThreadName(&m_thread, "engine");
    OSResumeThread(&m_thread);
    return true;
}

bool EngineThread::stop()
{
    if (m_abandoned)
        return false;
    if (!m_started)
        return true;
    m_quitting = true;
    if (!Present::joinHolding(m_thread, kStopMs, Present::kExitHoldMs, "engine thread")) {
        m_abandoned = true;
        return false;
    }
    m_started = false;
    return true;
}

int EngineThread::threadMain(int, const char** argv)
{
    // argv is the EngineThread that start() handed OSCreateThread.
    auto* thread = static_cast<EngineThread*>(const_cast<void*>(static_cast<const void*>(argv)));
    Session session(thread->m_screen, thread->m_input, thread->m_app, thread->m_quitting, thread->m_videoSource);
    session.run();
    return 0;
}

} // namespace App
