// The battery glyphs for WIIMOTE_BATTERY_ICON=1: one small icon per connected Wii Remote in the TV's top
// right corner, a player-colored strip, an outline and four bars for KPAD's battery 0 to 4 (red at 0
// and 1, yellow at 2, green at 3 and 4), blue bars while it charges. Solid rects like the calibration
// screen's, drawn by the cursor layer on both screens. Nothing of the console's is in here.

#pragma once

#include "WiimoteCalibrate.h"
#include "WiimoteLogic.h"

#include <cstdint>

namespace Present {

// What the glyph for a channel needs: connected, KPAD's battery 0 to 4 (-1 unknown), charging.
struct WiimoteBatteryState {
    bool connected { false };
    int8_t battery { -1 };
    bool charging { false };
};

constexpr int kBatteryMostRects = 4 * 8;

// The glyphs on a width x height picture, 1280 x 720 units scaled to it. Returns the rect count.
inline int wiimoteBatteryRects(const WiimoteBatteryState state[4], float width, float height, WiimoteCalibrationRect* out, int most)
{
    static const uint32_t player[4] = { 0x008cffff, 0xff4033ff, 0x00a65fff, 0xffb300ff };
    float scale = width / 1280.0f;
    (void)height;
    int count = 0;
    auto add = [&](float x, float y, float w, float h, uint32_t color) {
        if (count < most)
            out[count++] = { x * scale, y * scale, w * scale, h * scale, color };
    };
    int slot = 0;
    for (int channel = 0; channel < 4; ++channel) {
        if (!state[channel].connected)
            continue;
        float right = 1280 - 24;
        float top = 20 + 26 * slot++;
        float left = right - 46;
        int bars = state[channel].battery < 0 ? 0 : state[channel].battery > 4 ? 4 : state[channel].battery;
        uint32_t color = state[channel].charging ? 0x30a0f0ff : bars <= 1 ? 0xe04040ff : bars == 2 ? 0xe0c030ff : 0x40d040ff;
        add(left, top, 4, 18, player[channel]);
        add(left + 6, top, 36, 18, 0xffffffff);
        add(left + 42, top + 5, 3, 8, 0xffffffff);
        add(left + 8, top + 2, 32, 14, 0x202020ff);
        for (int bar = 0; bar < 4; ++bar)
            add(left + 10 + 7.5f * bar, top + 4, 6, 10, bar < bars || (state[channel].charging && bars == 0 && bar == 0) ? color : 0x505050ff);
    }
    return count;
}

} // namespace Present
