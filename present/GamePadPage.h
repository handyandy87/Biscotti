// GamePadControls driving a Biscotti View: GamePadInput's button events and the sticks once a loop
// go to window.wiiu.gamepad, then out as keys and View::scroll. Every app's engine thread holds
// one, starts it from its own table, and calls button() for each event it doesn't handle itself and
// sticks() once a loop.
//
// Provisional.

#pragma once

#include "Biscotti.h"
#include "GamePadControls.h"
#include "GamePadInput.h"

#include <coreinit/debug.h>
#include <vpad/input.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>

namespace Present {

// The engine key for a PadKey, when the engine sends the same code for it. False for one that goes to
// the page as a script event instead. Without tvKeys the color, info and channel keys go that way too.
inline bool biscottiKey(const PadKey& key, Biscotti::Key& out, bool tvKeys = true)
{
    struct Name {
        const char* name;
        int code;
        Biscotti::Key key;
    };
    static const Name names[] = {
        { "ArrowUp", 38, Biscotti::Key::Up }, { "ArrowDown", 40, Biscotti::Key::Down }, { "ArrowLeft", 37, Biscotti::Key::Left },
        { "ArrowRight", 39, Biscotti::Key::Right }, { "Enter", 13, Biscotti::Key::Enter }, { "Escape", 27, Biscotti::Key::Escape },
        { "Backspace", 8, Biscotti::Key::Backspace }, { "Tab", 9, Biscotti::Key::Tab }, { "PageUp", 33, Biscotti::Key::PageUp },
        { "PageDown", 34, Biscotti::Key::PageDown }, { "Home", 36, Biscotti::Key::Home }, { "End", 35, Biscotti::Key::End },
        { " ", 32, Biscotti::Key::Space }, { "MediaPlayPause", 415, Biscotti::Key::MediaPlayPause },
        { "MediaRewind", 412, Biscotti::Key::MediaRewind }, { "MediaFastForward", 417, Biscotti::Key::MediaFastForward },
        { "BrowserSearch", 170, Biscotti::Key::BrowserSearch }, { "BrowserHome", 172, Biscotti::Key::BrowserHome },
    };
    static const Name tvNames[] = {
        { "ColorF0Red", 403, Biscotti::Key::ColorF0Red }, { "ColorF1Green", 404, Biscotti::Key::ColorF1Green },
        { "ColorF2Yellow", 405, Biscotti::Key::ColorF2Yellow }, { "ColorF3Blue", 406, Biscotti::Key::ColorF3Blue },
        { "Info", 457, Biscotti::Key::Info }, { "ChannelUp", 427, Biscotti::Key::ChannelUp }, { "ChannelDown", 428, Biscotti::Key::ChannelDown },
    };
    if (!key.name)
        return false;
    auto find = [&](const auto& list) {
        for (auto& name : list) {
            if (name.code == key.code && !std::strcmp(name.name, key.name)) {
                out = name.key;
                return true;
            }
        }
        return false;
    };
    return find(names) || (tvKeys && find(tvNames));
}

// A keydown or keyup with the key's code as its keyCode and which, on the focused element, for keys
// no engine key sends.
inline std::string padKeyScript(bool down, const PadKey& key)
{
    char script[400];
    std::snprintf(script, sizeof(script),
        "(function(){var t=document.activeElement||document.body;"
        "if(t)t.dispatchEvent(new KeyboardEvent('%s',{key:'%s',keyCode:%d,which:%d,bubbles:true,cancelable:true}));})()",
        down ? "keydown" : "keyup", key.name, key.code, key.code);
    return script;
}

class GamePadPage {
public:
    explicit GamePadPage(ControlsTable table = defaultControls())
        : m_controls(std::move(table))
    {
    }

    GamePadControls& controls() { return m_controls; }

    // Reads the GAMEPAD_* switches with get, logs what it got, and hands the View
    // window.wiiu.gamepad and the input capabilities, from its next load.
    template<typename Get>
    void attach(Biscotti::View& view, Get get, const char* app)
    {
        applyControlSwitches(m_controls, get);
        // GAMEPAD_TV_KEYS=0 sends the color, info and channel keys as script events, not engine keys.
        const char* tvKeys = get("GAMEPAD_TV_KEYS");
        m_tvKeys = !(tvKeys && tvKeys[0] == '0' && !tvKeys[1]);
        auto& table = m_controls.table();
        OSReport("%s: GamePad keys %s, sticks %s (left %s, right %s), dead zone %.2f, curve %.2f, %.0f px a frame, TV keys %s\n", app,
            m_controls.keysOn() ? "on" : "off, GAMEPAD_KEYS=0", m_controls.sticksOn() ? "on" : "off, GAMEPAD_STICKS=0",
            stickUseName(table.left), stickUseName(table.right), table.tuning.deadZone, table.tuning.curve, table.tuning.maxPx,
            m_tvKeys ? "engine" : "script, GAMEPAD_TV_KEYS=0");
        Biscotti::View::GamePad handlers;
        handlers.setMapping = [this](const std::string& name, const std::string& action) {
            return m_controls.setPageMapping(name, action);
        };
        handlers.releaseKeys = [this](bool toApp) { m_controls.setPageHasPad(!toApp); };
        handlers.newPage = [this] { m_controls.resetPage(); };
        view.setGamePad(std::move(handlers));
    }

    // Called with each key press the controls send as an engine key, and whether the page used it,
    // for the app's key sounds.
    void onKeyDown(std::function<void(Biscotti::Key, bool)> hook) { m_keyDown = std::move(hook); }

    // For GamePadInput::setRepeat.
    uint32_t repeatButtons() const { return m_controls.repeatButtons(); }

    // One of GamePadInput's button events: to the page's buttondown and buttonup, then as its key.
    void button(Biscotti::View& view, const GamePadEvent& event)
    {
        PadEdge edge = event.kind == GamePadEvent::Kind::Press ? PadEdge::Press
            : event.kind == GamePadEvent::Kind::Release        ? PadEdge::Release
                                                               : PadEdge::Repeat;
        if (edge != PadEdge::Repeat) {
            if (const char* name = padButtonName(event.button))
                view.gamePadButton(name, event.button, edge == PadEdge::Press);
        }
        ControlsOutput out;
        m_controls.button(edge, event.button, out);
        send(view, out);
    }

    // The sticks at nowMs, -1 to 1 with up positive: to the page's stick event, then as scrolling.
    void sticks(Biscotti::View& view, double lx, double ly, double rx, double ry, double nowMs)
    {
        view.gamePadSticks(static_cast<float>(lx), static_cast<float>(ly), static_cast<float>(rx), static_cast<float>(ry));
        ControlsOutput out;
        m_controls.sticks(lx, ly, rx, ry, nowMs, out);
        send(view, out);
    }

    // The sticks from input's newest sample, centered while there's none.
    void sticks(Biscotti::View& view, GamePadInput& input, double nowMs)
    {
        VPADStatus status { };
        if (!input.status(status))
            status = { };
        sticks(view, status.leftStick.x, status.leftStick.y, status.rightStick.x, status.rightStick.y, nowMs);
    }

private:
    void send(Biscotti::View& view, const ControlsOutput& out)
    {
        for (auto& key : out.keys) {
            Biscotti::Key engineKey;
            if (biscottiKey(key.key, engineKey, m_tvKeys)) {
                bool used = view.key(engineKey, key.down);
                if (key.down && m_keyDown)
                    m_keyDown(engineKey, used);
            } else
                view.runJavaScript(padKeyScript(key.down, key.key));
        }
        if (out.scrollX || out.scrollY)
            view.scroll(out.scrollX, out.scrollY);
    }

    GamePadControls m_controls;
    std::function<void(Biscotti::Key, bool)> m_keyDown;
    bool m_tvKeys { true };
};

} // namespace Present
