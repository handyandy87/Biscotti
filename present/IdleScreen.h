// The idle manager (Idle.h) on the console for an app on the engine. It reads the switches, hears
// every GamePad sample through the screen's input filter, hears HOME through ProcUI, reads the
// players from ScreenWake, and draws the screensaver as the screen's cover: one textured quad a
// screen, sent to the GPU only on frames where it moves or fades.
//
// What it shows is the app's call: an image from its content (showImage), the date and time
// (showClock), or the Spotify ConnectU card (showCard), whose artwork it fetches once a track, off the frames' thread, at the size the
// card draws it.
//
// IDLE_APD=keep turns auto power-down off with IMDisableAPD while the screensaver shows and audio
// plays, and back on with IMEnableAPD after, only while IMIsAPDEnabled says the setting is on.
//
// Provisional.

#pragma once

#include "Idle.h"
#include "Screen.h"

#include <functional>
#include <memory>
#include <string>

namespace Present {

class IdleScreen {
public:
    // appOn is the app's default for IDLE and appSeconds its default for IDLE_SCREENSAVER_SECONDS.
    // log gets every line, from any thread.
    IdleScreen(Screen&, bool appOn, std::function<void(const std::string&)> log, double appSeconds = 900);
    ~IdleScreen();

    IdleScreen(const IdleScreen&) = delete;
    IdleScreen& operator=(const IdleScreen&) = delete;

    // A PNG with straight alpha, like /vol/content/screensaver.png. Before the first frame.
    void showImage(const std::string& png);
    // The card, with the logo PNG under its text and in the placeholder. Before the first frame.
    void showCard(const std::string& logoPng);
    // The date and the time, drawn white on the black. clock is called on the screen's thread about
    // once a second while the screensaver is up, and the picture is drawn again when either text
    // changes. Before the first frame.
    struct ClockText {
        std::string time, date;
    };
    void showClock(std::function<ClockText()> clock);
    // The CA file and the user agent the card's artwork fetches use, for the one the app made, from
    // the engine thread once the engine is up.
    static void setArtFetch(const std::string& caFile, const std::string& userAgent);

    // Once a frame on the screen's thread, before Screen::frame.
    void frame();

    IdleManager& manager();
    // The one the app made, for its engine thread, or nullptr when it made none or IDLE=0.
    static IdleManager* shared();

    struct State;

private:
    std::unique_ptr<State> m_state;
};

// A notice over both screens as the screen's cover: the headline, the reason and the hint under it,
// white and gray on black, from the next frame on. For an app that can't go on, with the screen up and nothing of
// its own drawing yet. The cover stays until removeCover().
void showNotice(Screen&, const std::string& headline, const std::string& reason, const std::string& hint);

} // namespace Present
