#include "AppRemotes.h"

#include "CalibrationFile.h"
#include "NativeAssets.h"
#include "TitleFiles.h"
#include "WiimoteCursorLayer.h"

#include <coreinit/debug.h>
#include <coreinit/time.h>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace Present {

namespace {

std::atomic<AppRemotes*> sharedRemotes { nullptr };

// The page doesn't get the remotes again until the button that closed the screen is let go.
constexpr int64_t kCloseGrace = 300000;
constexpr int64_t kDoneShown = 1000000;
constexpr int64_t kFailedShown = 1500000;
constexpr double kCountsPeriodMs = 10000;

int64_t nowUs()
{
    return static_cast<int64_t>(OSTicksToMicroseconds(OSGetSystemTime()));
}

bool switchOff(const char* value)
{
    return value && (!strcmp(value, "0") || !strcmp(value, "off"));
}

// What the map holds with no remotes: never started, so every call on it does nothing.
WiimoteInput& noRemotes()
{
    static WiimoteInput none;
    return none;
}

const char* kindName(WiimoteKind kind)
{
    const char* name = remoteKindName(kind);
    return *name ? name : "none";
}

} // namespace

AppRemotes::AppRemotes(Screen& screen, std::string dataDir, std::function<void(const char*)> log)
    : m_screen(screen)
    , m_dataDir(std::move(dataDir))
    , m_log(std::move(log))
{
}

AppRemotes::~AppRemotes()
{
    AppRemotes* self = this;
    sharedRemotes.compare_exchange_strong(self, nullptr);
    if (m_keyboardRemotes)
        m_screen.setKeyboardRemotes(nullptr);
    m_layer.reset();
    m_input.stop();
}

void AppRemotes::log(const char* format, ...)
{
    char line[256];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof line, format, args);
    va_end(args);
    if (m_log)
        m_log(line);
}

AppRemotes* AppRemotes::shared()
{
    return sharedRemotes.load();
}

bool AppRemotes::start()
{
    m_input.setLogSink(m_log);
    if (!m_input.start()) {
        log("WiimoteInput: not started (WIIMOTE=0, or its threads wouldn't start), no remotes in this app");
        return false;
    }
    m_calibrationOn = !switchOff(getenv("WIIMOTE_CALIBRATION"));
    bool keyboard = !switchOff(getenv("WIIMOTE_KEYBOARD"));
    if (keyboard) {
        m_screen.setKeyboardRemotes([this](int channel, KPADStatus& status) { return m_input.keyboardStatus(channel, status); });
        m_keyboardRemotes = true;
    }
    log("WiimoteInput: keyboard %s", keyboard ? "takes the remotes' pointer and buttons, WIIMOTE_KEYBOARD=0 for the GamePad only" : "hears the GamePad only, WIIMOTE_KEYBOARD=0");
    loadCalibration();

    NativeAssetsConfig config;
    config.layouts = { "DpdCursor" };
    config.sounds = { "-" };
    config.miiFiles = { };
    config.log = [this](const std::string& line) { log("%s", line.c_str()); };
    {
        TitleFiles title;
        StdioAssetFiles packed("/vol/content/");
        NativeAssets assets(title, packed);
        assets.load(config);
        m_layer = std::make_unique<WiimoteCursorLayer>(m_screen, m_input);
        bool loaded = m_layer->load(assets);
        const char* battery = getenv("WIIMOTE_BATTERY_ICON");
        bool icon = battery && !strcmp(battery, "1");
        m_layer->setBatteryIcon(icon);
        m_layer->setLog([this](const char* line) { log("%s", line); });
        log("WiimoteInput: battery icon %s", icon ? "on, one glyph per connected remote in the TV's top right corner" : "off, WIIMOTE_BATTERY_ICON=1 for on");
        log("WiimoteInput: hands %s, calibration screen %s", loaded ? "loaded from DpdCursor" : "missing (no DpdCursor textures), no hand draws",
            m_calibrationOn ? "on (hold - and + on a Wii Remote for 3 s), WIIMOTE_CALIBRATION=0 for off" : "off, WIIMOTE_CALIBRATION=0");
    }
    sharedRemotes.store(this);
    return true;
}

void AppRemotes::loadCalibration()
{
    const char* map = getenv("WIIMOTE_POINTER_MAP");
    if (map && *map) {
        log("WiimoteInput: pointer calibration from WIIMOTE_POINTER_MAP in env.txt, the saved one left alone");
        return;
    }
    if (!m_calibrationOn) {
        log("WiimoteInput: pointer calibration is the run-1 default, WIIMOTE_CALIBRATION=0");
        return;
    }
    std::string path = m_dataDir + "/wiimote-calibration.txt";
    std::string text;
    if (!readCalibrationText(path, text)) {
        log("WiimoteInput: pointer calibration is the run-1 default, none saved");
        return;
    }
    WiimoteCalibration calibration;
    if (wiimoteCalibrationParse(text.c_str(), calibration) && m_input.setCalibration(calibration))
        log("WiimoteInput: pointer calibration from wiimote-calibration.txt, %s", wiimoteCalibrationText(calibration).c_str());
    else
        log("WiimoteInput: wiimote-calibration.txt has nothing I can use, run-1 default");
}

void AppRemotes::saveCalibration(const WiimoteCalibration& calibration)
{
    std::string path = m_dataDir + "/wiimote-calibration.txt";
    bool ok = writeCalibrationText(path, "# The Wii Remote pointer's pos range across the TV: left, right, top, bottom.\n" + wiimoteCalibrationText(calibration) + "\n");
    log("WiimoteInput: calibration %s, %s", ok ? "saved to wiimote-calibration.txt" : "couldn't be saved, it lasts until the app closes",
        wiimoteCalibrationText(calibration).c_str());
}

void AppRemotes::frame()
{
    if (!m_input.running())
        return;
    int64_t now = nowUs();
    calibrationFrame(now);
    if (m_layer && !m_calibrator.active() && !m_resultSince)
        m_layer->update();
}

void AppRemotes::calibrationFrame(int64_t now)
{
    if (!m_calibrationOn)
        return;
    using State = WiimoteCalibrator::State;
    if (m_calibrator.state() == State::Off) {
        if (m_grantUntil && now >= m_grantUntil) {
            m_grantUntil = 0;
            m_calibrating.store(false);
        }
        for (int channel = 0; channel < WiimoteTuning::kChannels; ++channel) {
            WiimoteKind kind = m_input.info(channel).kind;
            uint32_t held = kind == WiimoteKind::Remote || kind == WiimoteKind::Nunchuk ? m_input.buttons(channel) : 0;
            if (m_combo.feed(channel, held, now) && !m_calibrating.load()) {
                m_calibrator.open(channel);
                m_calibrating.store(true);
                m_grantUntil = 0;
                m_shownStep = -1;
                m_shownState = -1;
                if (m_layer)
                    m_layer->setEnabled(false);
                log("WiimoteInput: calibration screen open on channel %d (%s), A on each target, B to cancel", channel, kindName(kind));
                break;
            }
        }
        return;
    }
    if (m_calibrator.active()) {
        float posX = 0, posY = 0;
        int64_t age = -1;
        if (!m_input.rawPos(m_calibrator.channel(), posX, posY, age))
            age = -1;
        int missed = m_calibrator.missed();
        int step = m_calibrator.step();
        if (m_calibrator.feed(m_input.buttons(m_calibrator.channel()), posX, posY, age) && m_calibrator.step() != step)
            log("WiimoteInput: calibration point %d of 4 taken", m_calibrator.step());
        if (m_calibrator.missed() != missed)
            log("WiimoteInput: calibration A with no sensor bar in sight, point %d not taken", step + 1);
        if (!m_input.info(m_calibrator.channel()).connected && m_calibrator.active()) {
            log("WiimoteInput: calibration remote went away, screen closed");
            m_calibrator.close();
            closeCalibration(now);
            return;
        }
        switch (m_calibrator.state()) {
        case State::Done:
            if (m_input.setCalibration(m_calibrator.result()))
                saveCalibration(m_calibrator.result());
            else
                log("WiimoteInput: calibration refused by the pointer logic, kept the old one");
            m_resultSince = now;
            break;
        case State::Failed:
            log("WiimoteInput: calibration points too close or crossed, kept the old one");
            m_resultSince = now;
            break;
        case State::Canceled:
            log("WiimoteInput: calibration canceled with B, kept the old one");
            m_calibrator.close();
            closeCalibration(now);
            return;
        default:
            break;
        }
        drawCalibration();
        return;
    }
    // Done or Failed: the frame shows for a moment, then the page is back.
    drawCalibration();
    int64_t shown = m_calibrator.state() == State::Done ? kDoneShown : kFailedShown;
    if (now - m_resultSince >= shown) {
        m_calibrator.close();
        closeCalibration(now);
    }
}

void AppRemotes::closeCalibration(int64_t now)
{
    m_resultSince = 0;
    m_screen.setCursorQuads(true, { });
    m_screen.setCursorQuads(false, { });
    m_shownStep = -1;
    m_shownState = -1;
    if (m_layer)
        m_layer->setEnabled(true);
    m_grantUntil = now + kCloseGrace;
}

void AppRemotes::drawCalibration()
{
    int state = static_cast<int>(m_calibrator.state());
    if (state == m_shownState && m_calibrator.step() == m_shownStep)
        return;
    m_shownState = state;
    m_shownStep = m_calibrator.step();
    float width = m_screen.pageWidth(), height = m_screen.pageHeight();
    Rect tvPage = m_screen.pageRect(true), drcPage = m_screen.pageRect(false);
    bool drc = tvPage.width > 0 && tvPage.height > 0 && drcPage.width > 0 && drcPage.height > 0;
    WiimoteCalibrationRect rects[16];
    int count = wiimoteCalibrationRects(m_calibrator, width, height, rects, 16);
    for (int screen = 0; screen < 2; ++screen) {
        bool tv = screen == 0;
        if (!tv && !drc)
            continue;
        std::vector<LayerQuad> quads;
        for (int i = 0; i < count; ++i) {
            float left = rects[i].x, top = rects[i].y, right = left + rects[i].width, bottom = top + rects[i].height;
            if (!tv) {
                left = drcPage.x + (left - tvPage.x) * drcPage.width / tvPage.width;
                right = drcPage.x + (right - tvPage.x) * drcPage.width / tvPage.width;
                top = drcPage.y + (top - tvPage.y) * drcPage.height / tvPage.height;
                bottom = drcPage.y + (bottom - tvPage.y) * drcPage.height / tvPage.height;
            }
            LayerQuad quad;
            uint32_t color = rects[i].color;
            quad.corners[0] = { left, top, 0, 0, color };
            quad.corners[1] = { right, top, 1, 0, color };
            quad.corners[2] = { right, bottom, 1, 1, color };
            quad.corners[3] = { left, bottom, 0, 1, color };
            quads.push_back(quad);
        }
        m_screen.setCursorQuads(tv, std::move(quads));
    }
}

RemotesPage::RemotesPage()
    : m_app(AppRemotes::shared())
    , m_map(m_app ? m_app->input() : noRemotes())
{
}

void RemotesPage::attach(Biscotti::View& view, const char* app, IdleManager* idle)
{
    start(app, idle);
    addView(view);
}

void RemotesPage::addView(Biscotti::View& view)
{
    if (m_pageRemotes)
        view.setRemotes(m_pageRemotes.get());
}

void RemotesPage::start(const char* app, IdleManager* idle)
{
    m_appName = app;
    if (!m_app) {
        OSReport("%s: WiimoteInput: no remotes in this app (WIIMOTE=0 or not started)\n", app);
        return;
    }
    WiimoteInput& input = m_app->input();
    m_map.setIdle(idle);
    m_pageRemotes = std::make_unique<PageRemotes<WiimoteInput>>(input, input.speakers() != nullptr);
    m_countsLogged = OSTicksToMilliseconds(OSGetSystemTime());
    m_app->log("WiimoteInput: %s takes the pointer, buttons and window.wiiu.input, idle wake %s, speaker %s", app, idle ? "on" : "off (no screensaver)",
        input.speakers() ? "on" : "off, WIIMOTE_SPEAKER=1 for on");
}

void RemotesPage::apply(Biscotti::View& view, int width, int height, std::vector<GamePadEvent>& buttons)
{
    m_events.clear();
    if (!m_app)
        return;
    WiimoteInput& input = m_app->input();
    bool blocked = m_app->screen().keyboardShown();
    if (blocked != m_blocked) {
        m_blocked = blocked;
        input.setBlocked(blocked);
        m_app->log("WiimoteInput: pointer %s", blocked ? "blocked while the keyboard is up" : "back, the keyboard is down");
    }
    input.take(m_events);
    for (const WiimoteEvent& e : m_events) {
        if (e.kind == WiimoteEvent::Kind::Connect || e.kind == WiimoteEvent::Kind::Disconnect)
            m_app->log("WiimoteInput: %s %s on channel %u", m_appName, e.kind == WiimoteEvent::Kind::Connect ? "connect" : "drop",
                static_cast<unsigned>(e.channel));
    }
    m_presses.clear();
    m_map.apply(view, m_events, width, height, m_app->calibrating(), m_presses);
    OSTime ticks = OSGetSystemTime();
    for (const WiimotePadPress& press : m_presses) {
        // A press read before the reader saw the keyboard come up is the keyboard's too, and so is
        // the release that ends it.
        if (blocked && press.edge != PadEdge::Release) {
            m_keyboardButtons |= press.button;
            continue;
        }
        if (press.edge == PadEdge::Release && (m_keyboardButtons & press.button)) {
            m_keyboardButtons &= ~press.button;
            continue;
        }
        GamePadEvent event;
        event.kind = press.edge == PadEdge::Press ? GamePadEvent::Kind::Press
            : press.edge == PadEdge::Release      ? GamePadEvent::Kind::Release
                                                  : GamePadEvent::Kind::Repeat;
        event.button = press.button;
        event.time = ticks;
        event.remote = true;
        buttons.push_back(event);
    }
    double now = OSTicksToMilliseconds(ticks);
    if (now - m_countsLogged >= kCountsPeriodMs) {
        m_countsLogged = now;
        std::string line = wiimotePageCountsLine(m_map.takeCounts());
        if (!line.empty())
            m_app->log("%s, %s", line.c_str(), m_appName);
    }
}

void RemotesPage::setMediaPlaying(bool playing)
{
    if (!m_app || playing == m_mediaPlaying)
        return;
    m_mediaPlaying = playing;
    m_app->input().setMediaPlaying(playing);
}

void RemotesPage::hover(uint32_t target)
{
    if (m_app)
        m_app->input().hover(target);
}

} // namespace Present
