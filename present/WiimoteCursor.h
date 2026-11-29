// Each remote's hand on the screen: whether it shows, where, its pose and how faded, from the
// logic's pointer state and the time, and the textured pieces that draw it, placed the way the
// browser's DpdCursor layout places them. Plain C++, so the Mac test runs it; WiimoteCursorLayer
// hands the pieces to the screen.
//
// The layout: four pictures under one pane at 0.78 scale, whose origin is the fingertip. A shadow,
// a glow in the player's color, the white hand and its outline with the player number in the
// player's color. CursorNumber frame 2 * player picks the textures and colors, the frame after it
// the grabbing hand. CursorState frame 0 is the hand, frame 1 the hand at 64 with no shadow, frame
// 2 the shadow alone, which is what the GamePad shows.

#pragma once

#include "WiimoteMotion.h"

#include <cstdint>

namespace Present {

namespace WiimoteCursorTuning {

// The screen the layout was made for. A TV of another size scales the hand by its width.
constexpr float kLayoutWidth = 1280;
constexpr float kLayoutHeight = 720;

}

// What one channel's hand shows. x and y go from 0 to 1 across the TV picture. alpha is the hand's
// on top of the look's own, 0 to 1, for the fades.
struct WiimotePointerState {
    bool shown { false };
    float x { 0 };
    float y { 0 };
    bool grabbing { false };
    bool faded { false };
    float alpha { 0 };
};

// The pointer logic's raw state turned into the hand's, at now. The owner shows while the logic
// shows its pointer; with WiimoteCursors::All another channel shows while its pos is recent. A hand
// that stays still fades at half of hide and goes at hide, and any move or press brings it back.
inline WiimotePointerState wiimotePointerLook(const WiimotePointerRaw& raw, int64_t now, WiimoteCursors mode, int64_t hide,
    int64_t posTimeout)
{
    using namespace WiimoteMotionTuning;
    WiimotePointerState state;
    if (mode == WiimoteCursors::Off || !raw.connected || !raw.havePos || raw.blocked)
        return state;
    bool shown = raw.owner ? raw.ownerShown : mode == WiimoteCursors::All && now - raw.lastValid < posTimeout;
    if (!shown)
        return state;
    int64_t still = raw.grabbing ? 0 : now - raw.lastMove;
    float alpha = 1;
    bool faded = false;
    if (hide > 0) {
        int64_t fadeAt = hide / 2;
        if (still >= hide + kCursorRamp)
            return state;
        if (still >= hide) {
            faded = true;
            alpha = kFadedAlpha * (1 - static_cast<float>(still - hide) / kCursorRamp);
        } else if (still >= fadeAt + kCursorRamp) {
            faded = true;
            alpha = kFadedAlpha;
        } else if (still >= fadeAt)
            alpha = 1 - (1 - kFadedAlpha) * static_cast<float>(still - fadeAt) / kCursorRamp;
    }
    state.shown = true;
    state.x = raw.x;
    state.y = raw.y;
    state.grabbing = raw.grabbing;
    state.faded = faded;
    state.alpha = alpha;
    return state;
}

// The layout's textures, in the order wiimoteCursorTextureName gives their names.
enum class WiimoteCursorTexture : uint8_t {
    Base, Hold,
    BaseAlpha1, BaseAlpha2, BaseAlpha3, BaseAlpha4,
    HoldAlpha1, HoldAlpha2, HoldAlpha3, HoldAlpha4,
    BaseShadow, HoldShadow,
    Count,
};

// As NativeAssets names them.
inline const char* wiimoteCursorTextureName(WiimoteCursorTexture texture)
{
    static const char* const names[] = {
        "layouts/DpdCursor/timg/CursorBase_00^t.bflim",
        "layouts/DpdCursor/timg/CursorHold_00^t.bflim",
        "layouts/DpdCursor/timg/CursorBaseAlpha_01^t.bflim",
        "layouts/DpdCursor/timg/CursorBaseAlpha_02^t.bflim",
        "layouts/DpdCursor/timg/CursorBaseAlpha_03^t.bflim",
        "layouts/DpdCursor/timg/CursorBaseAlpha_04^t.bflim",
        "layouts/DpdCursor/timg/CursorHoldAlpha_01^t.bflim",
        "layouts/DpdCursor/timg/CursorHoldAlpha_02^t.bflim",
        "layouts/DpdCursor/timg/CursorHoldAlpha_03^t.bflim",
        "layouts/DpdCursor/timg/CursorHoldAlpha_04^t.bflim",
        "layouts/DpdCursor/timg/CursorBaseShadow^t.bflim",
        "layouts/DpdCursor/timg/CursorHoldShadow^q.bflim",
    };
    int index = static_cast<int>(texture);
    return index >= 0 && index < static_cast<int>(WiimoteCursorTexture::Count) ? names[index] : "";
}

// One picture of the hand, in the screen's pixels. Its color is black + (white - black) * texel,
// times color, as LayerQuad has it; colors are 0xRRGGBBAA.
struct WiimoteCursorSprite {
    WiimoteCursorTexture texture { WiimoteCursorTexture::Base };
    float left { 0 };
    float top { 0 };
    float right { 0 };
    float bottom { 0 };
    uint32_t color { 0xffffffff };
    uint32_t black { 0x00000000 };
    uint32_t white { 0xffffffff };
};

enum class WiimoteCursorLook : uint8_t {
    // CursorState frame 0, or frame 1 when the state says faded.
    Hand,
    // Frame 2.
    ShadowOnly,
};

// The hand for channel at x, y in the screen's pixels, scale 1 on a 1280 x 720 screen, bottom
// piece first. Returns how many of out's four it filled.
inline int wiimoteCursorSprites(int channel, const WiimotePointerState& state, WiimoteCursorLook look, float x, float y, float scale,
    WiimoteCursorSprite out[4])
{
    if (!state.shown || channel < 0 || channel > 3 || !(state.alpha > 0) || !(scale > 0))
        return 0;
    // The pictures' rects from the layout, in 1280 x 720 pixels from the fingertip: left, top, size.
    struct Place {
        float left, top, size;
    };
    static const Place shadow { -38.22f, -6.24f, 99.84f };
    static const Place shadowUnder { -38.22f, -12.48f, 99.84f };
    static const Place glow { -40.716f, -14.976f, 104.832f };
    static const Place hand { -37.721f, -11.981f, 98.842f };
    static const Place outline { -38.22f, -12.48f, 99.84f };
    // CursorNumber's colors for players 1 to 4: the outline's white and the glow's black. The
    // glow's black keeps alpha 0, or the whole square fills with the color.
    static const uint32_t outlineColor[4] = { 0x008cffff, 0xff4033ff, 0x00a65fff, 0xffb300ff };
    static const uint32_t glowColor[4] = { 0x0099ff00, 0xff1a1a00, 0x00c00000, 0xff800000 };
    // The shadow material's gray.
    constexpr uint32_t kShadowBlack = 0x80808000;
    constexpr uint32_t kShadowWhite = 0x969696ff;
    // The shadow picture's own alpha.
    constexpr float kShadowAlpha = 200.0f / 255;

    bool grab = state.grabbing;
    float alpha = state.alpha > 1 ? 1 : state.alpha;
    auto put = [&](int at, WiimoteCursorTexture texture, const Place& place, float pieceAlpha) {
        WiimoteCursorSprite& sprite = out[at];
        sprite = WiimoteCursorSprite();
        sprite.texture = texture;
        sprite.left = x + place.left * scale;
        sprite.top = y + place.top * scale;
        sprite.right = sprite.left + place.size * scale;
        sprite.bottom = sprite.top + place.size * scale;
        float a = pieceAlpha * 255 + 0.5f;
        sprite.color = 0xffffff00u | static_cast<uint32_t>(a > 255 ? 255 : a);
    };
    WiimoteCursorTexture shadowTexture = grab ? WiimoteCursorTexture::HoldShadow : WiimoteCursorTexture::BaseShadow;
    if (look == WiimoteCursorLook::ShadowOnly) {
        put(0, shadowTexture, shadowUnder, kShadowAlpha * alpha);
        out[0].black = kShadowBlack;
        out[0].white = kShadowWhite;
        return 1;
    }
    int count = 0;
    if (!state.faded) {
        put(count, shadowTexture, shadow, kShadowAlpha * alpha);
        out[count].black = kShadowBlack;
        out[count++].white = kShadowWhite;
    }
    put(count, shadowTexture, glow, alpha);
    out[count++].black = glowColor[channel];
    put(count++, grab ? WiimoteCursorTexture::Hold : WiimoteCursorTexture::Base, hand, alpha);
    int number = static_cast<int>(grab ? WiimoteCursorTexture::HoldAlpha1 : WiimoteCursorTexture::BaseAlpha1) + channel;
    put(count, static_cast<WiimoteCursorTexture>(number), outline, alpha);
    out[count].black = 0x3c3c3c00;
    out[count++].white = outlineColor[channel];
    return count;
}

} // namespace Present
