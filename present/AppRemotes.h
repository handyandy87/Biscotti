// The Wii Remotes and Pro Controllers for an app on the engine. The main thread makes AppRemotes:
// it starts WiimoteInput, draws the hands over both screens with WiimoteCursorLayer and runs the
// calibration screen (WiimoteCalibrate.h). The engine thread holds a RemotesPage, which finds the
// one the main thread made and hands the remotes' events to its View through WiimotePageMap.
//
//   main:    Present::AppRemotes remotes(*screen, dataDir, log);  remotes.start();  ... remotes.frame() a frame
//   engine:  Present::RemotesPage m_remotes;  m_remotes.attach(view, "app");  m_remotes.apply(view, w, h, events)
//
// WIIMOTE=0 starts nothing and every call does nothing. The rest of the WIIMOTE_* switches are
// WiimoteLogic.h's, WiimoteMotion.h's and WiimoteCalibrate.h's.
//
// Provisional.

#pragma once

#include "Biscotti.h"
#include "GamePadInput.h"
#include "PageRemotes.h"
#include "Screen.h"
#include "WiimoteCalibrate.h"
#include "WiimoteInput.h"
#include "WiimotePage.h"

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace Present {

class WiimoteCursorLayer;

class AppRemotes {
public:
    // dataDir is the app's folder on the SD, where the calibration is saved. log gets every line,
    // from any thread.
    AppRemotes(Screen&, std::string dataDir, std::function<void(const char*)> log);
    // Takes the hands off, then stops the remotes.
    ~AppRemotes();

    AppRemotes(const AppRemotes&) = delete;
    AppRemotes& operator=(const AppRemotes&) = delete;

    // After env.txt is read and the GamePad is up (VPAD owns the sensor bar), and before the engine
    // thread starts: the hands' textures come from the browser's title through libmocha, which the
    // engine thread's UI sounds use too. False with WIIMOTE=0.
    bool start();
    // Once a frame on the main thread, before Screen::frame.
    void frame();

    bool running() const { return m_input.running(); }
    WiimoteInput& input() { return m_input; }
    Screen& screen() { return m_screen; }
    // The calibration screen has the remotes, and the page gets none of their input. Any thread.
    bool calibrating() const { return m_calibrating.load(); }
    void log(const char* format, ...) __attribute__((format(printf, 2, 3)));

    // The one the app made and started, for its engine thread, or nullptr.
    static AppRemotes* shared();

private:
    void loadCalibration();
    void saveCalibration(const WiimoteCalibration&);
    void calibrationFrame(int64_t now);
    void drawCalibration();
    void closeCalibration(int64_t now);

    Screen& m_screen;
    std::string m_dataDir;
    std::function<void(const char*)> m_log;
    WiimoteInput m_input;
    std::unique_ptr<WiimoteCursorLayer> m_layer;
    bool m_calibrationOn { true };
    // Whether the Screen's keyboard calls into m_input, which the destructor clears first.
    bool m_keyboardRemotes { false };
    WiimoteCalibrationCombo m_combo;
    WiimoteCalibrator m_calibrator;
    int m_shownStep { -1 };
    int m_shownState { -1 };
    int64_t m_resultSince { 0 };
    int64_t m_grantUntil { 0 };
    std::atomic<bool> m_calibrating { false };
};

// The engine thread's end: window.wiiu.input for the page, and each loop's events into the View.
class RemotesPage {
public:
    // Finds AppRemotes::shared(). With none, every call does nothing.
    RemotesPage();

    bool on() const { return m_app != nullptr; }

    // Hands view window.wiiu.input, from its next load, and logs what the remotes do in app. Before
    // the first load. idle is the screensaver remote input ends, or nullptr.
    void attach(Biscotti::View& view, const char* app, IdleManager* idle);
    // attach in two halves, for an app with a view per tab: start once, then addView for each view.
    void start(const char* app, IdleManager* idle);
    void addView(Biscotti::View& view);
    // Off for an app that takes the pointer itself; the buttons still come back.
    void setPointerToPage(bool on) { m_map.setPointerToPage(on); }
    // Off for an app with its own tap and scroll paths: clicks and scrolls come back in appEvents().
    void setClicksToPage(bool on) { m_map.setClicksToPage(on); }
    // Where the view sits on the TV, 0 to 1. The whole TV until set.
    void setPicture(float left, float top, float width, float height) { m_map.setPicture(left, top, width, height); }
    // A point 0 to 1 across the TV in the view's pixels. False off the view.
    bool toView(float x, float y, int& viewX, int& viewY) const { return m_map.toView(x, y, viewX, viewY); }
    const std::vector<WiimoteEvent>& appEvents() const { return m_map.appEvents(); }
    // Once a loop, before the app's own GamePad events go: the remotes' events to view, which is
    // width x height pixels, and their button edges onto buttons as GamePad events, for the app to
    // send through its GamePad path. The keyboard being up blocks the pointer.
    void apply(Biscotti::View& view, int width, int height, std::vector<GamePadEvent>& buttons);
    // The pointer's last place in the view's pixels, for an app that hit tests itself.
    bool lastPointer(int& x, int& y) const { return m_map.lastPointer(x, y); }
    // The events apply() took this loop, for an app that also wants them raw.
    const std::vector<WiimoteEvent>& events() const { return m_events; }
    void setMediaPlaying(bool playing);
    // For an app that hit tests the pointer itself: what's under it, 0 for nothing. A change onto
    // something pulses the pointing remote, and a click on it pulses select, as on a page's link.
    void hover(uint32_t target);

private:
    AppRemotes* m_app;
    WiimotePageMap<Biscotti::View, WiimoteInput> m_map;
    std::unique_ptr<PageRemotes<WiimoteInput>> m_pageRemotes;
    std::vector<WiimoteEvent> m_events;
    std::vector<WiimotePadPress> m_presses;
    // Buttons whose press came in while the keyboard was up, eaten until their release.
    uint32_t m_keyboardButtons { 0 };
    bool m_blocked { false };
    bool m_mediaPlaying { false };
    double m_countsLogged { 0 };
    const char* m_appName { "" };
};

} // namespace Present
