#include "BiscottiScreen.h"

#include "Screen.h"

#include <algorithm>
#include <coreinit/cache.h>
#include <coreinit/memdefaultheap.h>
#include <coreinit/time.h>
#include <cstring>
#include <gx2/mem.h>
#include <gx2/surface.h>
#include <vector>

namespace Biscotti {

namespace {

// Cairo's ARGB32 is A, R, G, B in memory on a big-endian CPU, which an R8G8B8A8 texture reads as
// red A, green R, blue G, alpha B. This puts them back.
constexpr uint32_t kCairoOrder = GX2_COMP_MAP(GX2_SQ_SEL_Y, GX2_SQ_SEL_Z, GX2_SQ_SEL_W, GX2_SQ_SEL_X);

constexpr int kGamePadWidth = 854;
constexpr int kGamePadHeight = 480;
// Spans held for the GPU past this merge into fewer, so a long absence doesn't grow the list.
constexpr size_t kMostWaitingSpans = 64;

double milliseconds(OSTime from, OSTime to)
{
    return OSTicksToMicroseconds(to - from) / 1000.0;
}

} // namespace

struct Layer::State {
    Display display { Display::TV };
    Box box;
    bool visible { true };
    float opacity { 1 };
    GX2Texture texture;
    Present::TextureId id { 0 };
    std::unique_ptr<Canvas> canvas;
    // Rows drawn on whose GPU invalidate waits for the GPU, while the HOME menu has it.
    std::vector<RowSpan> waiting;
    bool* placed { nullptr };
};

Layer::Layer(std::unique_ptr<State> state)
    : m_state(std::move(state))
{
}

Layer::~Layer() = default;

Display Layer::display() const
{
    return m_state->display;
}

Box Layer::box() const
{
    return m_state->box;
}

void Layer::moveTo(int x, int y)
{
    if (m_state->box.x == x && m_state->box.y == y)
        return;
    m_state->box.x = x;
    m_state->box.y = y;
    *m_state->placed = true;
}

void Layer::setVisible(bool visible)
{
    if (m_state->visible == visible)
        return;
    m_state->visible = visible;
    *m_state->placed = true;
}

void Layer::setOpacity(float opacity)
{
    opacity = std::max(0.0f, std::min(opacity, 1.0f));
    if (m_state->opacity == opacity)
        return;
    m_state->opacity = opacity;
    *m_state->placed = true;
}

bool Layer::visible() const
{
    return m_state->visible;
}

Canvas& Layer::canvas()
{
    return *m_state->canvas;
}

struct Screen::State {
    std::unique_ptr<Present::Screen> screen;
    std::vector<std::unique_ptr<Layer>> layers;
    // Layer memory taken off, which goes once a frame has passed.
    std::vector<void*> released;
    Color clear[2] { 0x000000ff, 0x000000ff };
    // Set when a layer moves, comes or goes, or a clear color changes, so the quads go again.
    bool placed { true };
    OSTime frameStart { 0 };
    OSTime lastFrame { 0 };
    double drawMs { 0 };
    double frameMs { 0 };
};

Screen::Screen()
    : m_state(std::make_unique<State>())
{
    // No page on either screen: the layers are the picture.
    m_state->screen = std::make_unique<Present::Screen>(Present::Layout { Present::Rect { }, false }, Present::Layout { Present::Rect { }, false });
}

Screen::~Screen()
{
    auto& state = *m_state;
    for (auto& layer : state.layers)
        state.screen->removeTexture(layer->m_state->id);
    // The screen waits for the GPU as it goes, so nothing reads the layers after this.
    state.screen.reset();
    for (auto& layer : state.layers)
        MEMFreeToDefaultHeap(layer->m_state->texture.surface.image);
    for (void* block : state.released)
        MEMFreeToDefaultHeap(block);
}

bool Screen::start()
{
    return m_state->screen->start();
}

const char* Screen::error() const
{
    return m_state->screen->error();
}

int Screen::width(Display display) const
{
    return display == Display::TV ? m_state->screen->pageWidth() : kGamePadWidth;
}

int Screen::height(Display display) const
{
    return display == Display::TV ? m_state->screen->pageHeight() : kGamePadHeight;
}

void Screen::setClearColor(Display display, Color color)
{
    color |= 0xff;
    Color& clear = m_state->clear[display == Display::TV ? 0 : 1];
    if (clear == color)
        return;
    clear = color;
    m_state->placed = true;
}

Layer* Screen::addLayer(Display display, const Box& box)
{
    if (box.empty())
        return nullptr;
    auto state = std::make_unique<Layer::State>();
    state->display = display;
    state->box = box;
    state->placed = &m_state->placed;
    GX2Texture& texture = state->texture;
    memset(&texture, 0, sizeof(texture));
    auto& surface = texture.surface;
    surface.dim = GX2_SURFACE_DIM_TEXTURE_2D;
    surface.width = box.width;
    surface.height = box.height;
    surface.depth = 1;
    surface.mipLevels = 1;
    surface.format = GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8;
    surface.aa = GX2_AA_MODE1X;
    surface.use = GX2_SURFACE_USE_TEXTURE;
    surface.tileMode = GX2_TILE_MODE_LINEAR_ALIGNED;
    texture.viewNumMips = 1;
    texture.viewNumSlices = 1;
    texture.compMap = kCairoOrder;
    GX2CalcSurfaceSizeAndAlignment(&surface);
    GX2InitTextureRegs(&texture);
    surface.image = MEMAllocFromDefaultHeapEx(surface.imageSize, std::max<uint32_t>(surface.alignment, 4));
    if (!surface.image)
        return nullptr;
    memset(surface.image, 0, surface.imageSize);
    DCFlushRange(surface.image, surface.imageSize);
    // The texture's rows are pitch texels apart, which cairo takes as its stride.
    state->canvas = std::make_unique<Canvas>(static_cast<uint32_t*>(surface.image), box.width, box.height, surface.pitch * 4);
    state->id = m_state->screen->addTexture(texture);
    if (!state->id || !state->canvas->ok()) {
        if (state->id)
            m_state->screen->removeTexture(state->id);
        MEMFreeToDefaultHeap(surface.image);
        return nullptr;
    }
    m_state->layers.push_back(std::unique_ptr<Layer>(new Layer(std::move(state))));
    m_state->placed = true;
    return m_state->layers.back().get();
}

void Screen::removeLayer(Layer* layer)
{
    auto& state = *m_state;
    auto found = std::find_if(state.layers.begin(), state.layers.end(), [layer](const auto& one) { return one.get() == layer; });
    if (found == state.layers.end())
        return;
    state.screen->removeTexture(layer->m_state->id);
    state.released.push_back(layer->m_state->texture.surface.image);
    state.layers.erase(found);
    state.placed = true;
}

void Screen::beginFrame()
{
    m_state->frameStart = OSGetSystemTime();
}

bool Screen::endFrame()
{
    auto& state = *m_state;
    Present::Screen& screen = *state.screen;
    bool drawn = false;
    for (auto& layer : state.layers) {
        Layer::State& one = *layer->m_state;
        auto rows = one.canvas->takeDirtyRows();
        if (rows.empty())
            continue;
        drawn = true;
        uint32_t rowBytes = one.texture.surface.pitch * 4;
        auto* image = static_cast<uint8_t*>(one.texture.surface.image);
        for (const RowSpan& span : rows)
            DCFlushRange(image + span.top * rowBytes, (span.bottom - span.top) * rowBytes);
        one.waiting.insert(one.waiting.end(), rows.begin(), rows.end());
        if (one.waiting.size() > kMostWaitingSpans)
            mergeRowSpans(one.waiting, kMostWaitingSpans);
    }
    // The GPU's texture cache can hold the rows from before, so they go out of it too, with the GPU
    // held, the way every other sender of commands holds it.
    screen.lockGPU(this);
    if (screen.gpuAvailable()) {
        for (auto& layer : state.layers) {
            Layer::State& one = *layer->m_state;
            uint32_t rowBytes = one.texture.surface.pitch * 4;
            auto* image = static_cast<uint8_t*>(one.texture.surface.image);
            for (const RowSpan& span : one.waiting)
                Present::invalidate(GX2_INVALIDATE_MODE_TEXTURE, image + span.top * rowBytes, (span.bottom - span.top) * rowBytes);
            one.waiting.clear();
        }
    }
    screen.unlockGPU();

    // Quads go again when anything moved or anything was drawn, so idle frames, if the app turns them
    // on, see the change.
    if (state.placed || drawn) {
        for (int which = 0; which < 2; ++which) {
            Display display = which ? Display::GamePad : Display::TV;
            std::vector<Present::LayerQuad> quads;
            Present::LayerQuad clear;
            float w = width(display);
            float h = height(display);
            float corners[4][2] = { { 0, 0 }, { w, 0 }, { w, h }, { 0, h } };
            for (int i = 0; i < 4; ++i) {
                clear.corners[i].x = corners[i][0];
                clear.corners[i].y = corners[i][1];
                clear.corners[i].color = state.clear[which];
            }
            clear.blend = Present::LayerBlend::Replace;
            quads.push_back(clear);
            for (auto& layer : state.layers) {
                const Layer::State& one = *layer->m_state;
                if (one.display != display || !one.visible || one.opacity <= 0)
                    continue;
                Present::LayerQuad quad;
                float left = one.box.x;
                float top = one.box.y;
                float right = left + one.box.width;
                float bottom = top + one.box.height;
                float place[4][4] = { { left, top, 0, 0 }, { right, top, 1, 0 }, { right, bottom, 1, 1 }, { left, bottom, 0, 1 } };
                // The texels are premultiplied, so opacity scales all four channels.
                uint32_t level = static_cast<uint32_t>(one.opacity * 255 + 0.5f);
                for (int i = 0; i < 4; ++i) {
                    quad.corners[i].x = place[i][0];
                    quad.corners[i].y = place[i][1];
                    quad.corners[i].u = place[i][2];
                    quad.corners[i].v = place[i][3];
                    quad.corners[i].color = level << 24 | level << 16 | level << 8 | level;
                }
                quad.texture = one.id;
                quad.blend = Present::LayerBlend::Premultiplied;
                quads.push_back(quad);
            }
            screen.setLayer(display == Display::TV, std::move(quads));
        }
        state.placed = false;
    }

    OSTime sent = OSGetSystemTime();
    if (state.frameStart)
        state.drawMs = milliseconds(state.frameStart, sent);
    bool shown = screen.frame();
    OSTime now = OSGetSystemTime();
    if (state.lastFrame)
        state.frameMs = milliseconds(state.lastFrame, now);
    state.lastFrame = now;
    // A frame has gone by since these were taken off, so nothing reads them now.
    for (void* block : state.released)
        MEMFreeToDefaultHeap(block);
    state.released.clear();
    return shown;
}

double Screen::drawMs() const
{
    return m_state->drawMs;
}

double Screen::frameMs() const
{
    return m_state->frameMs;
}

Present::Screen& Screen::present()
{
    return *m_state->screen;
}

} // namespace Biscotti
