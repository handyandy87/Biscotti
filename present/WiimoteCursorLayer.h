// The Wii Remote hands on the console: the browser's DpdCursor textures, one hand per remote, drawn
// over the app's image with Screen::setCursorQuads. The TV gets the hand at the TV's scale; the
// GamePad, which mirrors the TV picture, gets the hand's shadow where the page's rects put it, as
// the browser does. Never takes touch.
//
// The app loads NativeAssets with "DpdCursor" in its layouts and calls update() once a frame. A
// frame with nothing new costs the four pointerState() calls and a compare.

#pragma once

#include "NativeAssets.h"
#include "Screen.h"
#include "WiimoteInput.h"

#include <functional>
#include <vector>

namespace Present {

class WiimoteCursorLayer {
public:
    WiimoteCursorLayer(Screen&, WiimoteInput&);
    // Takes the textures and the hands off.
    ~WiimoteCursorLayer();

    // Adds the layout's textures from assets. False when any is missing, and nothing draws then.
    bool load(const NativeAssets&);
    // On by default. Off takes the hands off both screens.
    void setEnabled(bool);
    // Off by default. On draws a battery glyph for each connected Wii Remote in the TV's top right corner.
    void setBatteryIcon(bool on) { m_battery = on; }
    // Where the glyph's one log line goes, called from the update thread.
    void setLog(std::function<void(const char*)> log) { m_log = std::move(log); }
    // Once a frame, from the thread that drives the screen.
    void update();
    // Hands drawn in the last update, for the probe.
    int shown() const { return m_shown; }

private:
    void put(bool tv, std::vector<LayerQuad>& quads, std::vector<LayerQuad>& last);
    void clear();
    void addBattery(std::vector<LayerQuad> quads[2], const Rect& tvPage, const Rect& drcPage, bool drc);

    Screen& m_screen;
    WiimoteInput& m_input;
    TextureId m_textures[static_cast<int>(WiimoteCursorTexture::Count)] { };
    bool m_loaded { false };
    bool m_enabled { true };
    bool m_battery { false };
    std::function<void(const char*)> m_log;
    int m_shown { 0 };
    int m_batteryDrawn { -1 };
    std::vector<LayerQuad> m_last[2];
};

} // namespace Present
