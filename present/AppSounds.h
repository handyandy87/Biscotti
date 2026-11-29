// An app's UI sounds: the stock browser's decide, cancel, select, back, tab and scroll sounds,
// read once from the console's browser title (or a packed folder) and played by action through
// UiSoundBank. UI_SOUNDS=1 plays them and UI_SOUNDS=0 doesn't load them. Unset, an app with a page
// switch loads them muted until the page calls window.wiiu.sound.mute(false); any other app
// doesn't load them. Silent with one log line where the archive isn't there. Every call comes from the app's
// engine thread.
//
// With setSpeakers(), each action plays where its route says (UiSoundRoutes.h): the TV and GamePad
// unless the app routes it to a Wii Remote's speaker too, or only there. Through AX's remote mix the
// same voice feeds both, and with WIIMOTE_SPEAKER_SOURCE=pcm the remote gets the sound at 6 kHz
// through the speaker's own clock.
//
// Provisional.

#pragma once

#include "NativeAssets.h"
#include "UiSoundActions.h"
#include "UiSoundBank.h"
#include "UiSoundRoutes.h"
#include "WiimoteSpeaker.h"

#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

namespace Present {

class AppSounds {
public:
    // The voices the app's sounds take.
    static constexpr unsigned kVoices = UiSoundBank::kMaxVoices;

    // Unset, the apps that use AppSounds hold the sounds until their page's switch is on.
    static constexpr bool kOnByDefault = false;

    // Reads UI_SOUNDS and UI_SOUNDS_VOLUME, then every action's event from source, title first by
    // default, and lets go of the files before it returns. app goes in the log lines. Returns
    // whether any sound loaded. An app whose page has a Sounds switch passes pageSwitch, and then
    // an unset UI_SOUNDS loads them held; without it only UI_SOUNDS=1 loads them.
    bool load(AssetFiles& title, AssetFiles& packed, const char* app, std::function<void(const std::string&)> log,
        AssetSource source = AssetSource::Auto, bool pageSwitch = false);

    // Whether env.txt has UI_SOUNDS=1, which wins over the page's switch.
    static bool forcedByEnv()
    {
        const char* set = getenv("UI_SOUNDS");
        return set && set[0] == '1' && !set[1];
    }

    // Whether sounds are loaded, so window.wiiu.sound exists. They may still be held.
    bool on() const { return m_loaded; }
    // Whether UI_SOUNDS=1 turned them on for good, which the page's switch can't undo.
    bool forced() const { return m_forced; }
    // What the app adds to its page's address so the page knows: sounds=1 when forced, sounds=0
    // when the page's switch decides, sounds=off when UI_SOUNDS=0 or nothing loaded.
    const char* pageQuery() const { return m_forced && m_loaded ? "sounds=1" : m_loaded ? "sounds=0" : "sounds=off"; }

    // Plays action unless it has no event or the gate holds it back: the same one too soon, the
    // page muted them, or the app is in the HOME release. source is the Wii Remote channel whose button made it, -1 for
    // none. Returns whether it started.
    bool play(UiAction, int source = -1);
    // The same by the action's name, for window.wiiu.sound.play(). False for a name that isn't one.
    bool play(const std::string& name);
    // The same with route in place of the app's, for a page that names a target.
    bool play(const std::string& name, const UiSoundRoute& route);

    // The app's Wii Remote speakers, nullptr for none. They stay the app's and have to outlive this
    // or be taken off first.
    void setSpeakers(RemoteSpeakers*);
    // Where action plays from now on, the TV alone until set.
    void setRoute(UiAction, UiSoundRoute);
    void setRoutes(const UiSoundRoutes& routes);
    const UiSoundRoutes& routes() const { return m_routes; }
    // The action WIIMOTE_SPEAKER_CONNECT plays on a remote that connects, Check until set.
    void setConnectSound(UiAction action) { m_connectAction = action; }
    // Channel bits of the remote speakers that take sound now.
    uint8_t speakers() const;
    // Plays the connect sound on remotes that just connected. From the app's loop, and play() calls
    // it too.
    void poll();
    // The connect sound on channel's remote now, a semitone higher for each channel. False when it
    // didn't start.
    bool playConnect(int channel);
    void setMuted(bool muted) { m_gate.setMuted(muted); }
    bool muted() const { return m_gate.muted(); }

    // A finger on the page at x, y in view pixels: pressable is the engine's hit test there, 0 for
    // nothing pressable.
    void touchDown(uint64_t pressable, int x, int y);
    void touchMove(uint64_t pressable, int x, int y);
    void touchUp(uint64_t pressable, int x, int y);
    // Whether a finger is on something pressable it hasn't slid off.
    bool holding() const { return m_touch.holding(); }
    // A button mapped to a page key went down, and whether the page used it.
    void key(PageKey, bool used);

private:
    void line(const char* format, ...) __attribute__((format(printf, 2, 3)));
    bool start(UiAction, int source, const UiSoundRoute&, double rate, bool gated);
    void wantSpeakers();

    UiSoundBank m_bank;
    UiSoundGate m_gate;
    PageTouchSounds m_touch;
    SoundLogGate<static_cast<size_t>(UiAction::Count)> m_logGate;
    std::function<void(const std::string&)> m_log;
    std::string m_app;
    float m_volume { 1 };
    bool m_loaded { false };
    bool m_forced { false };
    RemoteSpeakers* m_speakers { nullptr };
    UiSoundRoutes m_routes;
    UiAction m_connectAction { UiAction::Check };
    bool m_pageRemote { false };
    bool m_loggedNoSpeakers { false };
    // Each sound at the remote's rate, made the first time the pcm source sends it.
    std::vector<std::vector<int16_t>> m_clips;
};

} // namespace Present
