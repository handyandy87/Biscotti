#include "WiimoteCursorLayer.h"

#include "WiimoteBattery.h"

namespace Present {

namespace {

// GamePad pixels.
constexpr float kDrcWidth = 854;

bool sameQuad(const LayerQuad& a, const LayerQuad& b)
{
    if (a.texture != b.texture || a.black != b.black || a.white != b.white)
        return false;
    for (int corner = 0; corner < 4; ++corner) {
        const LayerCorner& x = a.corners[corner];
        const LayerCorner& y = b.corners[corner];
        if (x.x != y.x || x.y != y.y || x.color != y.color)
            return false;
    }
    return true;
}

}

WiimoteCursorLayer::WiimoteCursorLayer(Screen& screen, WiimoteInput& input)
    : m_screen(screen)
    , m_input(input)
{
}

WiimoteCursorLayer::~WiimoteCursorLayer()
{
    clear();
    for (TextureId& texture : m_textures) {
        if (texture)
            m_screen.removeTexture(texture);
        texture = 0;
    }
}

bool WiimoteCursorLayer::load(const NativeAssets& assets)
{
    bool all = true;
    for (int i = 0; i < static_cast<int>(WiimoteCursorTexture::Count); ++i) {
        if (m_textures[i])
            continue;
        const Asset* asset = assets.open(wiimoteCursorTextureName(static_cast<WiimoteCursorTexture>(i)));
        BflimInfo info;
        if (!asset || !readBflim(asset->bytes.data(), asset->bytes.size(), info)) {
            all = false;
            continue;
        }
        LayerSurface surface;
        surface.format = static_cast<GX2SurfaceFormat>(info.surfaceFormat);
        surface.tileMode = static_cast<GX2TileMode>(info.tileMode);
        surface.swizzle = info.swizzle;
        surface.width = info.width;
        surface.height = info.height;
        surface.compMap = info.compMap;
        surface.image = asset->bytes.data();
        surface.imageSize = info.imageSize;
        m_textures[i] = m_screen.addTexture(surface);
        if (!m_textures[i])
            all = false;
    }
    m_loaded = all;
    return all;
}

void WiimoteCursorLayer::setEnabled(bool enabled)
{
    m_enabled = enabled;
    if (!enabled)
        clear();
}

void WiimoteCursorLayer::clear()
{
    for (int screen = 0; screen < 2; ++screen) {
        if (!m_last[screen].empty())
            m_screen.setCursorQuads(screen == 0, { });
        m_last[screen].clear();
    }
    m_shown = 0;
}

void WiimoteCursorLayer::update()
{
    if (!m_loaded || !m_enabled)
        return;
    float tvWidth = m_screen.pageWidth();
    float tvHeight = m_screen.pageHeight();
    Rect tvPage = m_screen.pageRect(true);
    Rect drcPage = m_screen.pageRect(false);
    bool drc = tvPage.width > 0 && tvPage.height > 0 && drcPage.width > 0 && drcPage.height > 0;
    float tvScale = tvWidth / WiimoteCursorTuning::kLayoutWidth;
    float drcScale = drc ? tvScale * drcPage.width / tvPage.width : 0;
    if (drc && drcScale > kDrcWidth / WiimoteCursorTuning::kLayoutWidth)
        drcScale = kDrcWidth / WiimoteCursorTuning::kLayoutWidth;

    std::vector<LayerQuad> quads[2];
    int shown = 0;
    // Player 1 last, so it's on top.
    for (int channel = 3; channel >= 0; --channel) {
        WiimotePointerState state = m_input.pointerState(channel);
        if (!state.shown)
            continue;
        ++shown;
        float x = state.x * tvWidth;
        float y = state.y * tvHeight;
        for (int screen = 0; screen < 2; ++screen) {
            bool tv = screen == 0;
            if (!tv && !drc)
                continue;
            float at = x, down = y;
            if (!tv) {
                at = drcPage.x + (x - tvPage.x) * drcPage.width / tvPage.width;
                down = drcPage.y + (y - tvPage.y) * drcPage.height / tvPage.height;
            }
            WiimoteCursorSprite sprites[4];
            int count = wiimoteCursorSprites(channel, state, tv ? WiimoteCursorLook::Hand : WiimoteCursorLook::ShadowOnly, at, down,
                tv ? tvScale : drcScale, sprites);
            for (int i = 0; i < count; ++i) {
                const WiimoteCursorSprite& sprite = sprites[i];
                LayerQuad quad;
                quad.texture = m_textures[static_cast<int>(sprite.texture)];
                quad.black = sprite.black;
                quad.white = sprite.white;
                quad.corners[0] = { sprite.left, sprite.top, 0, 0, sprite.color };
                quad.corners[1] = { sprite.right, sprite.top, 1, 0, sprite.color };
                quad.corners[2] = { sprite.right, sprite.bottom, 1, 1, sprite.color };
                quad.corners[3] = { sprite.left, sprite.bottom, 0, 1, sprite.color };
                quads[screen].push_back(quad);
            }
        }
    }
    m_shown = shown;
    if (m_battery)
        addBattery(quads, tvPage, drcPage, drc);
    put(true, quads[0], m_last[0]);
    put(false, quads[1], m_last[1]);
}

void WiimoteCursorLayer::addBattery(std::vector<LayerQuad> quads[2], const Rect& tvPage, const Rect& drcPage, bool drc)
{
    WiimoteBatteryState states[4];
    for (int channel = 0; channel < 4; ++channel) {
        WiimoteInfo info = m_input.info(channel);
        states[channel] = { info.connected && info.kind != WiimoteKind::Pro, info.battery, info.charging };
    }
    WiimoteCalibrationRect rects[kBatteryMostRects];
    int count = wiimoteBatteryRects(states, static_cast<float>(m_screen.pageWidth()), static_cast<float>(m_screen.pageHeight()), rects,
        kBatteryMostRects);
    for (int screen = 0; screen < 2; ++screen) {
        bool tv = screen == 0;
        if (!tv && !drc)
            continue;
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
            quads[screen].push_back(quad);
        }
    }
    if (count != m_batteryDrawn) {
        m_batteryDrawn = count;
        if (m_log)
            m_log(count ? "WiimoteInput: battery icons drawn for the connected remotes" : "WiimoteInput: no battery icon, no remote connected");
    }
}

void WiimoteCursorLayer::put(bool tv, std::vector<LayerQuad>& quads, std::vector<LayerQuad>& last)
{
    bool same = quads.size() == last.size();
    for (size_t i = 0; same && i < quads.size(); ++i)
        same = sameQuad(quads[i], last[i]);
    if (same)
        return;
    last = quads;
    m_screen.setCursorQuads(tv, std::move(quads));
}

} // namespace Present
