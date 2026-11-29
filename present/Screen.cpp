// The display setup follows WHBGfx from wut (zlib), with a 1280x720 TV picture on 1080p sets and
// no depth buffers, since nothing here draws in 3D. The TV's buffer can be 1920x1080 under the
// same picture (TvBuffer.h).

#include "Screen.h"

#include "BootHold.h"
#include "BoundedWait.h"
#include "CallbackSlot.h"
#include "Foreground.h"

#include "IdleFrames.h"
#include "KeyboardFlow.h"
#include "LayerPattern.h"
#include "KeyboardSwitch.h"
#include "KeyboardLocale.h"
#include "SwkbdKeys.h"
#include "TvBuffer.h"
#include "VideoSync.h"
#include "wiiucompat.h"

#include <coreinit/cache.h>
#include <coreinit/debug.h>
#include <coreinit/filesystem.h>
#include <coreinit/memdefaultheap.h>
#include <coreinit/memfrmheap.h>
#include <coreinit/memheap.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <gx2/clear.h>
#include <gx2/context.h>
#include <gx2/display.h>
#include <gx2/draw.h>
#include <gx2/event.h>
#include <gx2/mem.h>
#include <gx2/registers.h>
#include <gx2/sampler.h>
#include <gx2/shaders.h>
#include <gx2/state.h>
#include <gx2/surface.h>
#include <gx2/swap.h>
#include <gx2/texture.h>
#include <gx2/utils.h>
#include <gx2r/mem.h>
#include <nn/swkbd.h>
#include <proc_ui/procui.h>
#include <whb/gfx.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

#include "shaders/layer.h"
#include "shaders/nv12.h"
#include "shaders/nv12down.h"
#include "shaders/quad.h"
#include "shaders/yuv420p.h"

// In GX2 and wut's imports, not in its headers. Each sample is the GPU's clock when everything sent
// before it is done.
extern "C" void GX2SampleBottomGPUCycle(uint64_t* result);
extern "C" OSTime GX2GPUTimeToCPUTime(uint64_t time);

namespace Present {

Blocks invalidateBlocks(const void* start, uint32_t size)
{
    auto first = reinterpret_cast<uintptr_t>(start) & ~uintptr_t(0xff);
    auto end = (reinterpret_cast<uintptr_t>(start) + size + 0xff) & ~uintptr_t(0xff);
    return { first, static_cast<uint32_t>(end - first) };
}

void invalidate(GX2InvalidateMode mode, const void* start, uint32_t size)
{
    auto blocks = invalidateBlocks(start, size);
    GX2Invalidate(mode, reinterpret_cast<void*>(blocks.base), blocks.size);
}

namespace {

constexpr uint32_t kCommandBufferSize = 0x400000;
constexpr uint32_t kFrameHeapTag = 0x53435245;
// The most the release waits for the GPU lock before it gives the display back without it.
constexpr unsigned kReleaseLockMs = 100;
// The most the acquire waits for it before it takes the display back without it. A frame holds it
// for tens of ms at most; past this it's wedged, and HOME stays up while acquire waits.
constexpr unsigned kAcquireLockMs = 1000;
// The acquire's give-up line goes out at most once in this long.
constexpr unsigned kAcquireLineMs = 60000;
// How often the frames try for the display's buffers again after an acquire couldn't take them.
constexpr unsigned kAcquireRetryMs = 1000;
constexpr int kDRCWidth = 854;
constexpr int kDRCHeight = 480;
// A quad is four corners of position, in clip space, and texture coordinate, two floats each, in
// the order quad.vert reads them.
constexpr uint32_t kQuadStride = 4 * sizeof(float);
constexpr uint32_t kQuadBytes = 4 * kQuadStride;
// Each screen's quads: the page, the video box, the picture in it and the app's image.
constexpr int kPageQuad = 0;
constexpr int kBoxQuad = 1;
constexpr int kPictureQuad = 2;
constexpr int kOverlayQuad = 3;
constexpr int kQuadsPerScreen = 4;
constexpr int kQuads = 2 * kQuadsPerScreen;
// Screens by index, here and in every per-screen array.
constexpr int kTV = 0;
constexpr int kDRC = 1;
// Past this many rects, or when they cover less than half the box around them, one copy of the
// box costs less than a copy each.
constexpr size_t kMostRects = 16;

// The GPU timestamps each frame takes: its start, before the GamePad's page, before and after each
// screen's layer, and its end.
enum Stamp {
    kFrameStart,
    kTVLayer,
    kTVLayerDone,
    kDRCPage,
    kDRCLayer,
    kDRCLayerDone,
    kFrameDone,
    kStamps,
};
// The timestamps' buffer is whole 32-byte cache lines, so invalidating it before the CPU reads it
// can't take dirty bytes of whatever the allocator put next to it.
constexpr size_t kStampBytes = (kStamps * sizeof(uint64_t) + 31) & ~static_cast<size_t>(31);
static_assert(kStampBytes % 32 == 0 && kStampBytes >= kStamps * sizeof(uint64_t), "whole lines, all the timestamps");

// A corner of a layer quad as layer.vert reads it: position in clip space and texture coordinates,
// two floats each, then the corner's color and the quad's black and white, 0xRRGGBBAA each, then
// the warp scale and 1 for a projected texture, three floats, then where a second map gets read,
// two floats.
constexpr uint32_t kLayerVertexBytes = 4 * sizeof(float) + 3 * sizeof(uint32_t) + 3 * sizeof(float) + 2 * sizeof(float);

// Cairo's pixels are A,R,G,B in memory, which an R8G8B8A8 texture reads as x,y,z,w.
constexpr uint32_t kCairoOrder = GX2_COMP_MAP(GX2_SQ_SEL_Y, GX2_SQ_SEL_Z, GX2_SQ_SEL_W, GX2_SQ_SEL_X);
constexpr uint32_t kStraightOrder = GX2_COMP_MAP(GX2_SQ_SEL_X, GX2_SQ_SEL_Y, GX2_SQ_SEL_Z, GX2_SQ_SEL_W);

void* allocate(uint32_t size, uint32_t alignment)
{
    return MEMAllocFromDefaultHeapEx(size, std::max<uint32_t>(alignment, 4));
}

void release(void* block)
{
    if (block)
        MEMFreeToDefaultHeap(block);
}

// WHB's shader loaders put programs in GX2R buffers. Nothing asks GX2R for MEM1.
void* allocateForGX2R(GX2RResourceFlags, uint32_t size, uint32_t alignment)
{
    return allocate(size, alignment);
}

void releaseForGX2R(GX2RResourceFlags, void* block)
{
    release(block);
}

std::u16string toUTF16(const std::string& text)
{
    std::u16string out;
    for (size_t index = 0; index < text.size();) {
        auto byte = static_cast<unsigned char>(text[index]);
        int extra = byte >= 0xf0 ? 3 : byte >= 0xe0 ? 2 : byte >= 0xc0 ? 1 : 0;
        if (index + extra >= text.size() && extra)
            break;
        char32_t code = extra ? byte & (0x3f >> extra) : byte;
        for (int more = 1; more <= extra; ++more)
            code = (code << 6) | (static_cast<unsigned char>(text[index + more]) & 0x3f);
        index += extra + 1;
        if (code >= 0x10000) {
            code -= 0x10000;
            out.push_back(static_cast<char16_t>(0xd800 + (code >> 10)));
            out.push_back(static_cast<char16_t>(0xdc00 + (code & 0x3ff)));
        } else
            out.push_back(static_cast<char16_t>(code));
    }
    return out;
}

std::string toUTF8(const char16_t* text)
{
    std::string out;
    for (; text && *text; ++text) {
        char32_t code = *text;
        if (code >= 0xd800 && code < 0xdc00 && text[1] >= 0xdc00 && text[1] < 0xe000) {
            code = 0x10000 + ((code - 0xd800) << 10) + (text[1] - 0xdc00);
            ++text;
        }
        if (code < 0x80)
            out.push_back(static_cast<char>(code));
        else if (code < 0x800) {
            out.push_back(static_cast<char>(0xc0 | (code >> 6)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3f)));
        } else if (code < 0x10000) {
            out.push_back(static_cast<char>(0xe0 | (code >> 12)));
            out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3f)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3f)));
        } else {
            out.push_back(static_cast<char>(0xf0 | (code >> 18)));
            out.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3f)));
            out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3f)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3f)));
        }
    }
    return out;
}

// KEYBOARD_TRACE: the lines around each swkbd call, default on at debug. Read once, at the first.
static bool keyboardTraceOn()
{
    static int on = -1;
    if (on < 0) {
        const char* value = getenv("KEYBOARD_TRACE");
        on = wiiu_diag_trace_enabled(value);
        OSReport("Present::Screen: KEYBOARD_TRACE=%s, swkbd calls %s\n", value ? value : "(unset)", on ? "are traced" : "aren't traced");
    }
    return on;
}

static_assert(sizeof(SwkbdKeys::ReceiverArg) == sizeof(nn::swkbd::ReceiverArg), "ReceiverArg matches wut's");
static_assert(sizeof(void*) == 4, "the receiver's table holds 32-bit pointers");

// The keys' receiver slots. swkbd calls them during Calc with r3 = the receiver.
void keysDirty(SwkbdKeys::Receiver* receiver, const SwkbdKeys::DirtyInfo* info)
{
    if (receiver && info)
        SwkbdKeys::noteDirty(*receiver, *info);
}

void keysMoved(SwkbdKeys::Receiver* receiver, int)
{
    if (receiver)
        SwkbdKeys::noteMove(*receiver);
}

// A 2D R8G8B8A8 texture in linear memory, cleared to transparent black. use says what else the
// GPU does with it besides sampling.
bool initTexture(GX2Texture& texture, int width, int height, uint32_t order, uint32_t use)
{
    memset(&texture, 0, sizeof(texture));
    auto& surface = texture.surface;
    surface.dim = GX2_SURFACE_DIM_TEXTURE_2D;
    surface.width = width;
    surface.height = height;
    surface.depth = 1;
    surface.mipLevels = 1;
    surface.format = GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8;
    surface.aa = GX2_AA_MODE1X;
    surface.use = static_cast<GX2SurfaceUse>(use);
    surface.tileMode = GX2_TILE_MODE_LINEAR_ALIGNED;
    texture.viewNumMips = 1;
    texture.viewNumSlices = 1;
    texture.compMap = order;
    GX2CalcSurfaceSizeAndAlignment(&surface);
    GX2InitTextureRegs(&texture);
    surface.image = allocate(surface.imageSize, surface.alignment);
    if (!surface.image)
        return false;
    memset(surface.image, 0, surface.imageSize);
    DCFlushRange(surface.image, surface.imageSize);
    return true;
}

void initColorBuffer(GX2ColorBuffer& buffer, int width, int height)
{
    memset(&buffer, 0, sizeof(buffer));
    auto& surface = buffer.surface;
    surface.use = GX2_SURFACE_USE_TEXTURE_COLOR_BUFFER_TV;
    surface.dim = GX2_SURFACE_DIM_TEXTURE_2D;
    surface.width = width;
    surface.height = height;
    surface.depth = 1;
    surface.mipLevels = 1;
    surface.format = GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8;
    surface.aa = GX2_AA_MODE1X;
    surface.tileMode = GX2_TILE_MODE_DEFAULT;
    buffer.viewNumSlices = 1;
    GX2CalcSurfaceSizeAndAlignment(&surface);
    GX2InitColorBufferRegs(&buffer);
}

// A picture the app paints on the CPU and the frames sample. painted is what the app paints, shown
// what the frames sample. The app holds lock while it paints, and a frame holds it while its copy
// from painted to shown runs on the GPU.
struct Plane {
    GX2Texture painted;
    GX2Texture shown;
    std::mutex lock;
    // Rects changed since the last copy. Under lock.
    std::vector<GX2Rect> pending;
    // Something was handed over since the last frame took it. Under lock.
    bool handedOver { false };
    // The frame took lock and keeps it until the GPU is done with the copy.
    bool held { false };

    bool init(int width, int height)
    {
        return initTexture(painted, width, height, kCairoOrder, GX2_SURFACE_USE_TEXTURE)
            && initTexture(shown, width, height, kCairoOrder, GX2_SURFACE_USE_TEXTURE | GX2_SURFACE_USE_COLOR_BUFFER);
    }

    void free()
    {
        release(painted.surface.image);
        release(shown.surface.image);
        painted.surface.image = shown.surface.image = nullptr;
    }

    int width() const { return painted.surface.width; }
    int height() const { return painted.surface.height; }
    uint32_t* pixels() const { return static_cast<uint32_t*>(painted.surface.image); }
    int stride() const { return painted.surface.pitch * 4; }

    // From the painting thread, holding lock: takes the rows the rect covers out of the CPU's cache
    // for the GPU to read, and queues the rect.
    void changed(const Rect& rect)
    {
        int left = std::clamp(rect.x, 0, width());
        int top = std::clamp(rect.y, 0, height());
        int right = std::clamp(rect.x + rect.width, 0, width());
        int bottom = std::clamp(rect.y + rect.height, 0, height());
        if (left >= right || top >= bottom)
            return;
        pending.push_back({ left, top, right, bottom });
        // While a cover keeps frames from taking them, they go into one box.
        if (pending.size() > kMostRects * 4) {
            GX2Rect box = pending.front();
            for (auto& rect : pending) {
                box.left = std::min(box.left, rect.left);
                box.top = std::min(box.top, rect.top);
                box.right = std::max(box.right, rect.right);
                box.bottom = std::max(box.bottom, rect.bottom);
            }
            pending.assign(1, box);
        }
        DCFlushRange(reinterpret_cast<uint8_t*>(pixels()) + top * stride(), (bottom - top) * stride());
        handedOver = true;
    }

    // In a frame: when the app isn't painting and has handed something over, queues the copy of
    // what changed, adds it to draws and keeps lock until finish(). Returns whether there was
    // anything.
    bool take(unsigned& draws)
    {
        if (!lock.try_lock())
            return false;
        if (!handedOver) {
            lock.unlock();
            return false;
        }
        held = true;
        handedOver = false;
        if (pending.empty())
            return true;
        GX2Rect box = pending.front();
        uint64_t area = 0;
        for (auto& rect : pending) {
            box.left = std::min(box.left, rect.left);
            box.top = std::min(box.top, rect.top);
            box.right = std::max(box.right, rect.right);
            box.bottom = std::max(box.bottom, rect.bottom);
            area += static_cast<uint64_t>(rect.right - rect.left) * (rect.bottom - rect.top);
        }
        uint64_t boxArea = static_cast<uint64_t>(box.right - box.left) * (box.bottom - box.top);
        if (pending.size() > kMostRects || area * 2 < boxArea)
            pending.assign(1, box);
        // On the stack: a malloc here waits whenever the painting thread holds malloc's lock.
        std::array<GX2Point, kMostRects> points;
        for (size_t index = 0; index < pending.size(); ++index)
            points[index] = { pending[index].left, pending[index].top };
        invalidate(GX2_INVALIDATE_MODE_TEXTURE, painted.surface.image, painted.surface.imageSize);
        GX2CopySurfaceEx(&painted.surface, 0, 0, &shown.surface, 0, 0, pending.size(), pending.data(), points.data());
        ++draws;
        invalidate(static_cast<GX2InvalidateMode>(GX2_INVALIDATE_MODE_COLOR_BUFFER | GX2_INVALIDATE_MODE_TEXTURE),
            shown.surface.image, shown.surface.imageSize);
        pending.clear();
        return true;
    }

    void finish()
    {
        if (!held)
            return;
        held = false;
        lock.unlock();
    }
};

// Quads of a layer in a row that go to the GPU as one draw: first and count in vertices.
struct LayerRun {
    TextureId texture;
    LayerWrap wrapU;
    LayerWrap wrapV;
    LayerBlend blend;
    LayerAlphaTest alphaTest;
    float alphaRef;
    TextureId projected;
    LayerWrap projectedWrapU;
    LayerWrap projectedWrapV;
    TextureId warp;
    uint32_t first;
    uint32_t count;

    bool drawsLike(const LayerQuad& quad) const
    {
        return quad.texture == texture && quad.wrapU == wrapU && quad.wrapV == wrapV && quad.blend == blend
            && quad.alphaTest == alphaTest && quad.alphaRef == alphaRef && quad.projected == projected
            && quad.projectedWrapU == projectedWrapU && quad.projectedWrapV == projectedWrapV && quad.warp == warp;
    }
};

GX2TexClampMode clampMode(LayerWrap wrap)
{
    switch (wrap) {
    case LayerWrap::Repeat:
        return GX2_TEX_CLAMP_MODE_WRAP;
    case LayerWrap::Mirror:
        return GX2_TEX_CLAMP_MODE_MIRROR;
    case LayerWrap::Clamp:
        break;
    }
    return GX2_TEX_CLAMP_MODE_CLAMP;
}

GX2CompareFunction compareFunction(LayerAlphaTest test)
{
    switch (test) {
    case LayerAlphaTest::Never:
        return GX2_COMPARE_FUNC_NEVER;
    case LayerAlphaTest::Less:
        return GX2_COMPARE_FUNC_LESS;
    case LayerAlphaTest::LessOrEqual:
        return GX2_COMPARE_FUNC_LEQUAL;
    case LayerAlphaTest::Equal:
        return GX2_COMPARE_FUNC_EQUAL;
    case LayerAlphaTest::NotEqual:
        return GX2_COMPARE_FUNC_NOT_EQUAL;
    case LayerAlphaTest::GreaterOrEqual:
        return GX2_COMPARE_FUNC_GEQUAL;
    case LayerAlphaTest::Greater:
        return GX2_COMPARE_FUNC_GREATER;
    case LayerAlphaTest::Always:
        break;
    }
    return GX2_COMPARE_FUNC_ALWAYS;
}

} // namespace

struct Screen::State {
    Layout layouts[2];
    char error[128] {};
    bool started { false };
    bool foreground { false };
    // Each screen stays off, and so on the system's boot screen, until a frame has something on it.
    // The frames' own.
    BootHold bootHolds[2];
    // The page and each overlay have had something handed over and copied since the start, so
    // their pictures aren't empty. The frames' own.
    bool pageShown { false };
    bool overlayShown[2] { false, false };

    // Held around every command sent to GX2 from its core, by the frames and by anything else that
    // draws there (Screen::lockGPU). gpuHolder is whoever held it last.
    std::mutex gpuLock;
    const void* gpuHolder { nullptr };
    // Set as a release starts and cleared at the acquire. A release that can't take gpuLock in
    // kReleaseLockMs gives the display back without it, and whoever holds it sees this through
    // gpuAvailable() before its next GX2 call.
    std::atomic<bool> releasePending { false };
    // prepareKeyboard() asked for the keyboard to be made at the next frame.
    std::atomic<bool> keyboardPrepare { false };
    LineLimit acquireLine { kAcquireLineMs };
    LineLimit smallerLine { kAcquireLineMs };
    LineLimit noRoomLine { kAcquireLineMs };
    // Set when an acquire couldn't take the display's buffers back, so the frames try again.
    AcquireRetry acquireRetry { kAcquireRetryMs };
    // The app's pass, under gpuLock.
    Screen::Pass* pass { nullptr };
    // The frame's draws and context states so far, the ones other holders set after taking the GPU
    // from someone else included, and what takeCountLines() reports on. Under gpuLock.
    unsigned frameDraws { 0 };
    // The draws in the frame countFrame closed last, for the boot hold's log line.
    unsigned lastFrameDraws { 0 };
    unsigned frameContextStates { 0 };
    // The frame's waits on the layer and layout locks and its keyboard draws, for the warning's
    // split. Under gpuLock.
    OSTime frameLockWait { 0 };
    OSTime frameKeyboardDraw { 0 };
    Screen::FrameCounts countWindow;
    // Counts each call that changes what a frame draws, for idle frames. idle is the frames'.
    std::atomic<uint32_t> changes { 0 };
    std::atomic<bool> idleOn { false };
    IdleFrames idle;
    void changed() { changes.fetch_add(1, std::memory_order_release); }

    void* commandBuffer { nullptr };
    GX2TVRenderMode tvMode { GX2_TV_RENDER_MODE_WIDE_720P };
    Present::TvBuffer tvSize { Present::TvRender::Wide720, 1280, 720, 1280, 720 };
    GX2DrcRenderMode drcMode { GX2_DRC_RENDER_MODE_SINGLE };
    uint32_t tvScanSize { 0 };
    uint32_t drcScanSize { 0 };
    void* tvScan { nullptr };
    void* drcScan { nullptr };
    GX2ColorBuffer tvBuffer {};
    GX2ColorBuffer drcBuffer {};
    GX2ContextState* tvContext { nullptr };
    GX2ContextState* drcContext { nullptr };

    WHBGfxShaderGroup textureShader {};
    bool shaderLoaded { false };
    // The NV12 shader, for video, and the one for pictures drawn smaller than they are, with the
    // registers their uniforms go in: the matrix and range for both, and the downscale's texel sizes.
    WHBGfxShaderGroup videoShader {};
    bool videoShaderLoaded { false };
    uint32_t videoRange { 0 };
    uint32_t videoMatrix { 0 };
    WHBGfxShaderGroup downscaleShader {};
    bool downscaleShaderLoaded { false };
    uint32_t lumaTexelsRegister { 0 };
    uint32_t chromaTexelsRegister { 0 };
    uint32_t downscaleRange { 0 };
    uint32_t downscaleMatrix { 0 };
    // Whether downscaleShader draws a picture smaller than it is, once decided: by the app, or by
    // VIDEO_DOWNSCALE when the first picture is drawn.
    bool downscale { true };
    bool downscaleDecided { false };
    // How many times smaller than it is each screen draws the picture, and what the log last said
    // about it: the picture's size, and the scale in hundredths.
    float pictureScale[2] {};
    int loggedPicture[2][3] {};
    // The three-plane shader, for a software decoder's pictures, and its uniforms' registers.
    WHBGfxShaderGroup yuvShader {};
    bool yuvShaderLoaded { false };
    uint32_t yuvRange { 0 };
    uint32_t yuvMatrix { 0 };
    uint32_t yuvField { 0 };
    uint32_t yuvRows { 0 };
    // The field of an interlaced picture this frame shows, and the last picture's look as the log
    // line gave it.
    FieldPicker fieldPicker;
    Field field { Field::Both };
    char pictureLook[96] {};

    // The app's layers. Textures by id, which any thread may add or take away, under layerLock. A
    // texture taken away leaves the map right away, and its memory goes at the start of the next
    // frame, once the frame before is done on the GPU.
    WHBGfxShaderGroup layerShader {};
    bool layerShaderLoaded { false };
    std::mutex layerLock;
    struct LayerTexture {
        GX2Texture texture;
        // Not drawn yet, so the GPU's texture cache can still hold what its memory had before.
        bool fresh { true };
        // Whether its memory goes when it's taken away, false for the app's own.
        bool owned { true };
    };
    std::unordered_map<TextureId, LayerTexture> layerTextures;
    TextureId nextTexture { 1 };
    std::vector<void*> removedImages;
    // What a quad with no texture reads: one white texel.
    GX2Texture whiteTexel {};
    // By wrapU, then wrapV.
    GX2Sampler layerSamplers[3][3] {};
    // Where the GPU writes each frame's timestamps, and the times they gave for the last one.
    uint64_t* stamps { nullptr };
    Screen::GPUTimes gpuTimes;
    // Each screen's layer: the quads the app handed over last, under layerLock, and the vertices and
    // runs the frames draw, made from them at the start of the frame after.
    struct Layer {
        std::vector<LayerQuad> pending;
        bool handedOver { false };
        std::vector<LayerRun> runs;
        uint8_t* vertices { nullptr };
        uint32_t capacity { 0 };
    } layers[2];
    // The Wii Remote cursors, the same way, over the app's image.
    Layer cursorLayers[2];
    // Quads that go with the painted page, in its pixels: as the page last handed them over, under
    // the page's lock, and as the frames last took them with a page. Each screen's vertices get made
    // again when new ones come or the page moves on that screen.
    std::vector<LayerQuad> pendingPageQuads;
    bool pageQuadsHandedOver { false };
    std::vector<LayerQuad> pageQuads;
    Layer pageLayers[2];
    // The cover: up, and each screen's quads as last handed over, under coverLock, and as the frames
    // made them into vertices.
    std::mutex coverLock;
    bool coverUp { false };
    bool coverHandedOver { false };
    // The display's buffers came back from HOME and the cover has to go on them again.
    bool coverRedraw { false };
    std::vector<LayerQuad> pendingCover[2];
    Layer covers[2];
    // The boot pictures from showBootImage(), drawn under each frame while the screen's hold has
    // no content yet. The frames' own, and the texture ids 0 once let go.
    Layer bootLayers[2];
    TextureId bootTextures[2] { 0, 0 };
    // Under its own lock, so the GamePad's reader never waits on a frame.
    std::mutex filterLock;
    std::function<bool(const VPADStatus&)> inputFilter;
    Rect pageLayerAt[2];
    bool pageLayerStale[2] { false, false };
    // Each screen's size in the units everything on it is placed in, the TV picture's on the TV,
    // and its buffer's pixels to one unit.
    int screenWidth[2] {};
    int screenHeight[2] {};
    float pixelScale[2] { 1, 1 };
    GX2Sampler sampler {};
    VideoSource* videoSource { nullptr };
    // The page from the GPU, when there's a source, as the frames last took it.
    PageSource* pageSource { nullptr };
    PageFrame sourcePage;
    VideoFrame picture;
    bool havePicture { false };
    // Frames that drew a picture on each screen, in the page's box or its own.
    std::atomic<uint32_t> videoFrames[2] { };
    float* quads { nullptr };

    Plane page;
    Plane overlays[2];
    // Where the app last asked the page to go on each screen, and where the last frame put it after
    // fitting. Under layoutLock.
    std::mutex layoutLock;
    Rect askedPage[2];
    Rect ownBox[2];
    float ownZoom[2] { 1, 1 };
    float askedAlpha[2] { 1, 1 };
    // This frame's, from ownBox.
    bool ownBoxShown[2] { };
    // This frame's page alpha, from askedAlpha.
    float pageAlpha[2] { 1, 1 };
    Rect drawnPage[2];
    // The page rect the log last said, per screen.
    Rect reportedPage[2];
    // The 1x1 texture that fills the video box, and the 0xRRGGBB it holds.
    GX2Texture fill {};
    // Linear copies of the last TV and GamePad frames, made on request.
    GX2Texture tvCopy {};
    GX2Texture drcCopy {};
    uint32_t fillColor { 0xffffffff };

    // The system keyboard. The frames own swkbd itself; what other threads ask for and get back
    // goes through keyboardLock.
    bool keyboardMade { false };
    void* keyboardMemory { nullptr };
    FSClient* keyboardClient { nullptr };
    bool keyboardOnTV { false };
    // swkbd's art expects an sRGB target. On a UNORM one its grays come out dark and its
    // translucent parts blend in the wrong space. It draws through an sRGB view of the same buffer
    // unless KEYBOARD_SRGB=0.
    bool keyboardSRGBDecided { false };
    bool keyboardSanitizeDecided { false };
    // KEYBOARD_SPLIT, read at the first ask with an edge.
    bool keyboardSplitDecided { false };
    bool keyboardSRGB { false };
    // AppearInputForm keeps pointers to these while the keyboard is up.
    std::u16string keyboardText;
    std::u16string keyboardHint;
    std::u16string keyboardOk;
    // KEYBOARD_LANGUAGE and KEYBOARD_REGION, read when the keyboard is made.
    KeyboardLocale::Choice keyboardLocale;
    // Whether what's up is the keys alone, and what swkbd keeps pointers to while they are.
    bool keyboardKeys { false };
    SwkbdKeys::Vtable keysVtable;
    SwkbdKeys::Receiver keysReceiver;
    std::vector<char16_t> keysBuffer;
    // The keys' character limit, -1 for none.
    int keysLimit { -1 };
    std::mutex keyboardLock;
    // The frames' time in Calc and in the sub-thread calcs run inline, since the last line. Frames'
    // thread only.
    uint32_t keyboardCalcFrames { 0 };
    OSTime keyboardCalcTicks { 0 };
    OSTime keyboardCalcMost { 0 };
    OSTime keyboardInlineTicks { 0 };
    OSTime keyboardInlineMost { 0 };
    OSTime keyboardCalcLineAt { 0 };
    // The lines waiting for the next runKeyboard to log them.
    std::vector<std::string> keyboardExtraLines;
    KeyboardFlow keyboardFlow;
    // The app's latest sample, and where the keyboard's lines go, empty for OSReport.
    VPADStatus keyboardSample {};
    CallbackSlot<bool(int, KPADStatus&)> keyboardRemotes;
    // Frames the keyboard has run on remote samples since it appeared, and the channels it last heard.
    int keyboardRemoteFrames { 0 };
    uint32_t keyboardRemoteChannels { 0 };
    std::function<void(const std::string&)> keyboardLog;
    // Where the lines around each swkbd call go, empty for OSReport.
    std::function<void(const std::string&)> keyboardTrace;

    // The video box and its color as the page last handed them over (under the page's lock), as the
    // frames last took them with the painted page, and as the frames draw them, from whichever page
    // they draw.
    bool pendingVideo { false };
    Rect pendingVideoRect;
    uint32_t pendingVideoColor { 0 };
    bool paintedVideo { false };
    Rect paintedVideoRect;
    uint32_t paintedVideoColor { 0 };
    bool video { false };
    Rect videoRect;
    uint32_t videoColor { 0 };

    // The sync trace, under gpuLock. The box the page quads went around, as handed over and as the
    // frames took it with them, and the one the layer went around, the same way under layerLock.
    bool syncTrace { false };
    bool pendingPageBox { false };
    Rect pendingPageBoxRect;
    bool pageBox { false };
    Rect pageBoxRect;
    bool layerBoxHandedOver { false };
    bool pendingLayerBox { false };
    Rect pendingLayerBoxRect;
    bool layerBox { false };
    Rect layerBoxRect;
    // How far the painted page's hole was from its box when a frame last took it, -1 when that
    // wasn't looked at.
    int holeApart { -1 };
    Rect syncBoxBefore;
    SyncWindow syncWindow;
    unsigned pictureRun { 0 };
    unsigned controlsRun { 0 };

    void fail(const char* what)
    {
        snprintf(error, sizeof(error), "%s", what);
        OSReport("Present::Screen: %s\n", what);
    }

    // The display's buffers, which live in MEM1 and the foreground bucket, both of which go back to
    // the system while the HOME menu is up.
    bool acquire()
    {
        MEMHeapHandle mem1 = MEMGetBaseHeapHandle(MEM_BASE_HEAP_MEM1);
        MEMHeapHandle bucket = MEMGetBaseHeapHandle(MEM_BASE_HEAP_FG);
        if (!MEMRecordStateForFrmHeap(mem1, kFrameHeapTag)) {
            fail("MEM1 won't take a state");
            return false;
        }
        tvScan = MEMAllocFromFrmHeapEx(bucket, tvScanSize, GX2_SCAN_BUFFER_ALIGNMENT);
        drcScan = MEMAllocFromFrmHeapEx(bucket, drcScanSize, GX2_SCAN_BUFFER_ALIGNMENT);
        tvBuffer.surface.image = MEMAllocFromFrmHeapEx(mem1, tvBuffer.surface.imageSize, tvBuffer.surface.alignment);
        drcBuffer.surface.image = MEMAllocFromFrmHeapEx(mem1, drcBuffer.surface.imageSize, drcBuffer.surface.alignment);
        if (!tvScan || !drcScan || !tvBuffer.surface.image || !drcBuffer.surface.image) {
            give();
            Present::TvBuffer smaller;
            if (Present::smallerTvBuffer(tvSize, smaller)) {
                unsigned heldBack = 0;
                if (smallerLine.pass(consoleMs(), heldBack))
                    OSReport("Present::Screen: no room for a %dx%d TV buffer, the TV gets %dx%d (%u more since the last line)\n",
                        tvSize.width, tvSize.height, smaller.width, smaller.height, heldBack);
                setTvBuffer(smaller);
                return acquire();
            }
            snprintf(error, sizeof(error), "%s", "no room for the display's buffers");
            unsigned heldBack = 0;
            if (noRoomLine.pass(consoleMs(), heldBack))
                OSReport("Present::Screen: no room for the display's buffers (%u more since the last line)\n", heldBack);
            return false;
        }
        invalidate(GX2_INVALIDATE_MODE_CPU, tvScan, tvScanSize);
        invalidate(GX2_INVALIDATE_MODE_CPU, drcScan, drcScanSize);
        invalidate(GX2_INVALIDATE_MODE_CPU, tvBuffer.surface.image, tvBuffer.surface.imageSize);
        invalidate(GX2_INVALIDATE_MODE_CPU, drcBuffer.surface.image, drcBuffer.surface.imageSize);
        OSReport("Present::Screen: MEM1 has %u KiB left after the display's buffers\n",
            static_cast<unsigned>(MEMGetAllocatableSizeForFrmHeapEx(mem1, 4) / 1024));
        GX2SetTVBuffer(tvScan, tvScanSize, tvMode, GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8, GX2_BUFFERING_MODE_DOUBLE);
        GX2SetTVScale(tvSize.width, tvSize.height);
        GX2SetDRCBuffer(drcScan, drcScanSize, drcMode, GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8, GX2_BUFFERING_MODE_DOUBLE);
        foreground = true;
        bootHolds[kTV].reset();
        bootHolds[kDRC].reset();
        // The buffers are new and the screens are off until a frame draws, so idle frames draw the next.
        changed();
        {
            std::lock_guard<std::mutex> locker(coverLock);
            coverRedraw = coverUp;
        }
        return true;
    }

    // The TV's buffer and scan mode for size, before the buffers are taken. The picture's size
    // stays what it is.
    void setTvBuffer(const Present::TvBuffer& size)
    {
        tvSize = size;
        switch (size.mode) {
        case Present::TvRender::Standard480:
            tvMode = GX2_TV_RENDER_MODE_STANDARD_480P;
            break;
        case Present::TvRender::Wide480:
            tvMode = GX2_TV_RENDER_MODE_WIDE_480P;
            break;
        case Present::TvRender::Wide720:
            tvMode = GX2_TV_RENDER_MODE_WIDE_720P;
            break;
        case Present::TvRender::Wide1080:
            tvMode = GX2_TV_RENDER_MODE_WIDE_1080P;
            break;
        }
        uint32_t unused;
        GX2CalcTVSize(tvMode, GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8, GX2_BUFFERING_MODE_DOUBLE, &tvScanSize, &unused);
        initColorBuffer(tvBuffer, size.width, size.height);
        pixelScale[kTV] = Present::tvPixelScale(size);
    }

    void give()
    {
        GX2DrawDone();
        MEMFreeToFrmHeap(MEMGetBaseHeapHandle(MEM_BASE_HEAP_FG), MEM_FRM_HEAP_FREE_ALL);
        MEMFreeByStateToFrmHeap(MEMGetBaseHeapHandle(MEM_BASE_HEAP_MEM1), kFrameHeapTag);
        tvScan = drcScan = nullptr;
        tvBuffer.surface.image = drcBuffer.surface.image = nullptr;
        foreground = false;
    }

    // What the ProcUI callbacks reach: the screen from start() on, until its destructor clears it.
    static ForegroundTarget<State> foregroundTarget;

    static uint32_t acquired(void*)
    {
        foregroundTarget.run([](State& state) { state.foregroundAcquired(); });
        return 0;
    }

    static uint32_t released(void*)
    {
        foregroundTarget.run([](State& state) { state.foregroundReleased(); });
        return 0;
    }

    // Never waits on the lock past kAcquireLockMs: ProcUI can't hand the foreground back until this
    // returns.
    void foregroundAcquired()
    {
        bool locked = lockWithinOrReport(gpuLock, kAcquireLockMs, consoleMs, consoleSleepOneMs, acquireLine,
            [](unsigned ms, unsigned heldBack) {
                OSReport("acquire: gave up waiting for the GPU lock after %u ms, the display comes back without it (%u more since "
                         "the last line)\n",
                    ms, heldBack);
            });
        gpuHolder = this;
        if (acquire()) {
            acquireRetry.reset();
        } else {
            acquireRetry.failed(consoleMs());
            OSReport("Present::Screen: the display's buffers didn't come back from the HOME menu, the frames try again every %u ms\n",
                kAcquireRetryMs);
        }
        releasePending = false;
        if (locked)
            gpuLock.unlock();
    }

    // Never waits on the lock past kReleaseLockMs: ProcUI can't finish the release until this returns.
    void foregroundReleased()
    {
        releasePending = true;
        acquireRetry.reset();
        bool locked = lockWithin(gpuLock, kReleaseLockMs, consoleMs, consoleSleepOneMs);
        if (!locked)
            OSReport("Present::Screen: the release couldn't take the GPU lock in %u ms, the frame gives it up\n", kReleaseLockMs);
        gpuHolder = this;
        give();
        if (locked)
            gpuLock.unlock();
    }

    void setContext(GX2ContextState* context)
    {
        GX2SetContextState(context);
        ++frameContextStates;
    }

    void draw(GX2PrimitiveMode mode, uint32_t count, uint32_t first)
    {
        GX2DrawEx(mode, count, first, 1);
        ++frameDraws;
    }

    // Takes lock, any wait for it going into the frame's lock time.
    void lockCounted(std::mutex& lock)
    {
        if (lock.try_lock())
            return;
        OSTime asked = OSGetSystemTime();
        lock.lock();
        frameLockWait += OSGetSystemTime() - asked;
    }

    // The core time this thread used before it last went off its core, which changes during a
    // frame only when the frame lost the core.
    static uint64_t ranBefore() { return OSGetCurrentThread()->coreTimeConsumedNs; }

    void clearFrame() { frameDraws = frameContextStates = 0, frameLockWait = frameKeyboardDraw = 0; }

    // At the end of a frame, still under gpuLock: its counts into the window, and fresh ones for
    // the next frame. ranAtStart is ranBefore() when the frame started sending.
    void countFrame(double drawMs, uint64_t ranAtStart)
    {
        auto& window = countWindow;
        ++window.frames;
        window.draws += frameDraws;
        lastFrameDraws = frameDraws;
        window.mostDraws = std::max(window.mostDraws, frameDraws);
        window.drawMs += drawMs;
        window.mostDrawMs = std::max(window.mostDrawMs, drawMs);
        window.mostContextStates = std::max(window.mostContextStates, frameContextStates);
        if (frameDraws > Screen::kDrawBudget || drawMs > Screen::kDrawBudgetMs) {
            ++window.overBudget;
            window.overMs += drawMs;
            window.overLockMs += OSTicksToMicroseconds(frameLockWait) / 1000.0;
            window.overKeyboardMs += OSTicksToMicroseconds(frameKeyboardDraw) / 1000.0;
            if (ranBefore() != ranAtStart)
                ++window.overOffCore;
        }
        clearFrame();
    }

    GX2ContextState* makeContext(GX2ColorBuffer& buffer)
    {
        auto* context = static_cast<GX2ContextState*>(allocate(sizeof(GX2ContextState), GX2_CONTEXT_STATE_ALIGNMENT));
        if (!context)
            return nullptr;
        GX2SetupContextStateEx(context, TRUE);
        GX2SetContextState(context);
        GX2SetColorBuffer(&buffer, GX2_RENDER_TARGET_0);
        GX2SetViewport(0, 0, buffer.surface.width, buffer.surface.height, 0.0f, 1.0f);
        GX2SetScissor(0, 0, buffer.surface.width, buffer.surface.height);
        GX2SetDepthOnlyControl(FALSE, FALSE, GX2_COMPARE_FUNC_ALWAYS);
        GX2SetCullOnlyControl(GX2_FRONT_FACE_CCW, FALSE, FALSE);
        return context;
    }

    // A quad in the screen's pixels, turned into clip space, with its texture read from 0 to u
    // across and 0 to v down. Clip space has y up, and a texture's first row is at its top.
    void placeQuad(int screen, int quad, float left, float top, float right, float bottom, float u = 1, float v = 1,
        float u0 = 0, float v0 = 0)
    {
        float width = screenWidth[screen];
        float height = screenHeight[screen];
        float x0 = left / width * 2 - 1;
        float x1 = right / width * 2 - 1;
        float y0 = 1 - top / height * 2;
        float y1 = 1 - bottom / height * 2;
        float* corner = quads + (screen * kQuadsPerScreen + quad) * 16;
        const float corners[16] = { x0, y0, u0, v0, x1, y0, u, v0, x1, y1, u, v, x0, y1, u0, v };
        memcpy(corner, corners, sizeof(corners));
    }

    // The page scaled to fit inside asked and centered there. A side that comes within a pixel of
    // the rect's fills it, since the TV page's shape is 1280:720 and the GamePad's 854:480. Part of
    // asked past the screen's edge stays where it is and doesn't show, except kWholeScreen, which
    // is the screen's own rect. Empty when nothing of asked is on the screen.
    Rect fitPage(int screen, const Rect& requested) const
    {
        const Rect asked = requested.x == kWholeScreen.x && requested.y == kWholeScreen.y && requested.width == kWholeScreen.width
                && requested.height == kWholeScreen.height
            ? Rect { 0, 0, screenWidth[screen], screenHeight[screen] }
            : requested;
        int left = asked.x;
        int top = asked.y;
        int right = asked.x + asked.width;
        int bottom = asked.y + asked.height;
        if (right <= std::max(left, 0) || bottom <= std::max(top, 0) || left >= screenWidth[screen] || top >= screenHeight[screen] || !page.width()
            || !page.height())
            return { };
        float scale = std::min(static_cast<float>(right - left) / page.width(), static_cast<float>(bottom - top) / page.height());
        int width = std::max(1, static_cast<int>(page.width() * scale + 0.5f));
        int height = std::max(1, static_cast<int>(page.height() * scale + 0.5f));
        if (right - left - width <= 1)
            width = right - left;
        if (bottom - top - height <= 1)
            height = bottom - top;
        return { left + (right - left - width) / 2, top + (bottom - top - height) / 2, width, height };
    }

    void updateFill()
    {
        if (videoColor == fillColor)
            return;
        fillColor = videoColor;
        auto* texel = static_cast<uint32_t*>(fill.surface.image);
        // R,G,B,A in memory, the way the texture reads them.
        texel[0] = (videoColor << 8) | 0xff;
        invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, fill.surface.image, fill.surface.imageSize);
    }

    // The picture fitted inside the video box and centered, the box in the screen's pixels, then
    // zoom times that, with its texture coordinates ending where the picture does and cut in from
    // both sides where it overhangs the box. snap stretches a picture close to the box's shape to it.
    void placePicture(int screen, float boxLeft, float boxTop, float boxWidth, float boxHeight, float zoom = 1, bool snap = false)
    {
        float aspect = static_cast<float>(picture.width) / picture.height;
        float width = boxWidth;
        float height = boxHeight;
        float box = boxHeight > 0 ? boxWidth / boxHeight : aspect;
        if (!snap || std::fabs(aspect / box - 1) > Screen::kVideoBoxSnap) {
            if (box > aspect)
                width = boxHeight * aspect;
            else
                height = boxWidth / aspect;
        }
        width *= zoom;
        height *= zoom;
        float u = static_cast<float>(picture.width) / picture.luma->surface.width;
        float v = static_cast<float>(picture.height) / picture.luma->surface.height;
        float u0 = 0;
        float v0 = 0;
        if (width > boxWidth) {
            u0 = u * (1 - boxWidth / width) / 2;
            u -= u0;
            width = boxWidth;
        }
        if (height > boxHeight) {
            v0 = v * (1 - boxHeight / height) / 2;
            v -= v0;
            height = boxHeight;
        }
        float left = boxLeft + (boxWidth - width) / 2;
        float top = boxTop + (boxHeight - height) / 2;
        placeQuad(screen, kPictureQuad, left, top, left + width, top + height, u, v, u0, v0);
        float shownWidth = (u - u0) * picture.luma->surface.width;
        float shownHeight = (v - v0) * picture.luma->surface.height;
        pictureScale[screen] = Present::pictureToBuffer(shownWidth, shownHeight, width, height, pixelScale[screen]);
        int logged[3] = { picture.width, picture.height, static_cast<int>(pictureScale[screen] * 100 + 0.5f) };
        if (memcmp(logged, loggedPicture[screen], sizeof(logged))) {
            memcpy(loggedPicture[screen], logged, sizeof(logged));
            OSReport("Present::Screen: video %dx%d at %.2f:1 on the %s, %s\n", picture.width, picture.height, pictureScale[screen],
                screen == kTV ? "TV" : "GamePad", downscaling(screen) ? "averaged over each pixel" : "one tap");
        }
    }

    void decideDownscale()
    {
        if (downscaleDecided)
            return;
        downscaleDecided = true;
        const char* value = getenv("VIDEO_DOWNSCALE");
        downscale = !value || strcmp(value, "0");
        OSReport("Present::Screen: VIDEO_DOWNSCALE=%s, video drawn over %.1f:1 smaller %s\n", value ? value : "(unset)",
            Screen::kDownscaleFrom, downscale ? "gets averaged over each pixel" : "gets one tap");
    }

    bool downscaling(int screen) const
    {
        return downscale && downscaleShaderLoaded && picture.format != PictureFormat::Yuv420p && pictureScale[screen] > Screen::kDownscaleFrom;
    }

    // A plane's texel size in texture coordinates and the last texel center inside the picture, for
    // downscaleShader.
    static void planeTexels(const GX2Texture& plane, float pictureWidth, float pictureHeight, float (&out)[4])
    {
        float texelWidth = 1.0f / plane.surface.width;
        float texelHeight = 1.0f / plane.surface.height;
        out[0] = texelWidth;
        out[1] = texelHeight;
        out[2] = (pictureWidth - 0.5f) * texelWidth;
        out[3] = (pictureHeight - 0.5f) * texelHeight;
    }

    // A line when the pictures change format, size, matrix, range or field order.
    void logPictureLook()
    {
        char look[sizeof(pictureLook)];
        const char* matrix = picture.matrix == ColorMatrix::Bt601 ? "BT.601" : "BT.709";
        const char* range = picture.fullRange ? "full" : "limited";
        if (picture.format == PictureFormat::Nv12)
            snprintf(look, sizeof(look), "NV12 %dx%d %s %s", picture.width, picture.height, matrix, range);
        else
            snprintf(look, sizeof(look), "YUV420P %dx%d %s %s %s", picture.width, picture.height, matrix, range,
                !picture.interlaced ? "progressive" : picture.topFieldFirst ? "interlaced top first" : "interlaced bottom first");
        if (!strcmp(look, pictureLook))
            return;
        strcpy(pictureLook, look);
        OSReport("Present::Screen: video %s\n", look);
    }

    void drawPicture(int screen)
    {
        bool averaged = downscaling(screen);
        GX2SetColorControl(GX2_LOGIC_OP_COPY, 0x00, FALSE, TRUE);
        YuvUniforms yuv = yuvUniforms(picture.matrix, picture.fullRange);
        if (picture.format == PictureFormat::Yuv420p) {
            GX2SetFetchShader(&yuvShader.fetchShader);
            GX2SetVertexShader(yuvShader.vertexShader);
            GX2SetPixelShader(yuvShader.pixelShader);
            float fieldValues[4] = { field == Field::Both ? 0.0f : 1.0f, field == Field::Bottom ? 1.0f : 0.0f, 0, 0 };
            float rows[4] = { static_cast<float>(picture.luma->surface.height), static_cast<float>(picture.height),
                static_cast<float>(picture.chroma->surface.height), static_cast<float>((picture.height + 1) / 2) };
            GX2SetPixelUniformReg(yuvRange, 4, yuv.range);
            GX2SetPixelUniformReg(yuvMatrix, 4, yuv.matrix);
            GX2SetPixelUniformReg(yuvField, 4, fieldValues);
            GX2SetPixelUniformReg(yuvRows, 4, rows);
            GX2SetPixelTexture(picture.cr, 2);
            GX2SetPixelSampler(&sampler, 2);
        } else {
            auto& shader = averaged ? downscaleShader : videoShader;
            GX2SetFetchShader(&shader.fetchShader);
            GX2SetVertexShader(shader.vertexShader);
            GX2SetPixelShader(shader.pixelShader);
            GX2SetPixelUniformReg(averaged ? downscaleRange : videoRange, 4, yuv.range);
            GX2SetPixelUniformReg(averaged ? downscaleMatrix : videoMatrix, 4, yuv.matrix);
            if (averaged) {
                float luma[4];
                float chroma[4];
                planeTexels(*picture.luma, picture.width, picture.height, luma);
                planeTexels(*picture.chroma, picture.width / 2.0f, picture.height / 2.0f, chroma);
                GX2SetPixelUniformReg(lumaTexelsRegister, 4, luma);
                GX2SetPixelUniformReg(chromaTexelsRegister, 4, chroma);
            }
        }
        GX2SetPixelTexture(picture.luma, 0);
        GX2SetPixelTexture(picture.chroma, 1);
        GX2SetPixelSampler(&sampler, 0);
        GX2SetPixelSampler(&sampler, 1);
        GX2SetAttribBuffer(0, kQuadBytes, kQuadStride, quads + (screen * kQuadsPerScreen + kPictureQuad) * 16);
        draw(GX2_PRIMITIVE_MODE_QUADS, 4, 0);
    }

    void drawQuad(const GX2Texture& texture, int screen, int quad, bool blend)
    {
        GX2SetFetchShader(&textureShader.fetchShader);
        GX2SetVertexShader(textureShader.vertexShader);
        GX2SetPixelShader(textureShader.pixelShader);
        GX2SetColorControl(GX2_LOGIC_OP_COPY, blend ? 0x01 : 0x00, FALSE, TRUE);
        GX2SetPixelTexture(&texture, 0);
        GX2SetPixelSampler(&sampler, 0);
        GX2SetAttribBuffer(0, kQuadBytes, kQuadStride, quads + (screen * kQuadsPerScreen + quad) * 16);
        draw(GX2_PRIMITIVE_MODE_QUADS, 4, 0);
    }

    void beginScreen(GX2ContextState* context, GX2ColorBuffer& buffer)
    {
        setContext(context);
        GX2ClearColor(&buffer, 0.0f, 0.0f, 0.0f, 1.0f);
        ++frameDraws;
        // Clearing leaves the GPU's state behind, and the buffer can move while HOME is up.
        setContext(context);
        GX2SetColorBuffer(&buffer, GX2_RENDER_TARGET_0);
        // The TV's buffer can get smaller on an acquire after the context state was made.
        GX2SetViewport(0, 0, buffer.surface.width, buffer.surface.height, 0.0f, 1.0f);
        GX2SetScissor(0, 0, buffer.surface.width, buffer.surface.height);
        // Premultiplied: the page's color plus what's under it by what the page leaves.
        GX2SetBlendControl(GX2_RENDER_TARGET_0, GX2_BLEND_MODE_ONE, GX2_BLEND_MODE_INV_SRC_ALPHA, GX2_BLEND_COMBINE_MODE_ADD, TRUE,
            GX2_BLEND_MODE_ONE, GX2_BLEND_MODE_INV_SRC_ALPHA, GX2_BLEND_COMBINE_MODE_ADD);
    }

    // The box's color, the video in it, and the page over them, where the frame placed them. A
    // screen with its own box gets the picture alone.
    void drawPage(int screen)
    {
        if (ownBoxShown[screen]) {
            if (havePicture)
                drawPicture(screen);
            return;
        }
        if (video)
            drawQuad(fill, screen, kBoxQuad, false);
        if (video && havePicture)
            drawPicture(screen);
        float alpha = pageAlpha[screen];
        if (alpha <= 0)
            return;
        // Below 1 the blend takes the page's premultiplied color times alpha, and what's under by
        // what the page itself leaves, so a hole for the video stays a hole.
        if (alpha < 1) {
            GX2SetBlendConstantColor(alpha, alpha, alpha, alpha);
            GX2SetBlendControl(GX2_RENDER_TARGET_0, GX2_BLEND_MODE_BLEND_FACTOR, GX2_BLEND_MODE_INV_SRC_ALPHA, GX2_BLEND_COMBINE_MODE_ADD,
                TRUE, GX2_BLEND_MODE_BLEND_FACTOR, GX2_BLEND_MODE_INV_SRC_ALPHA, GX2_BLEND_COMBINE_MODE_ADD);
        }
        drawQuad(pageSource && sourcePage.texture ? *sourcePage.texture : page.shown, screen, kPageQuad, true);
        if (alpha < 1)
            GX2SetBlendControl(GX2_RENDER_TARGET_0, GX2_BLEND_MODE_ONE, GX2_BLEND_MODE_INV_SRC_ALPHA, GX2_BLEND_COMBINE_MODE_ADD, TRUE,
                GX2_BLEND_MODE_ONE, GX2_BLEND_MODE_INV_SRC_ALPHA, GX2_BLEND_COMBINE_MODE_ADD);
    }

    // A screen's layer as vertices in clip space, four to a quad, and the runs of quads that draw
    // together, the quads' pixels scaled and moved to the screen's by scaleX, scaleY, left and top.
    // A list too big for the memory left leaves the screen with no layer.
    void buildLayer(Layer& layer, int screen, const std::vector<LayerQuad>& quads, float left = 0, float top = 0, float scaleX = 1,
        float scaleY = 1)
    {
        layer.runs.clear();
        uint32_t needed = quads.size() * 4;
        if (needed > layer.capacity) {
            release(layer.vertices);
            layer.vertices = static_cast<uint8_t*>(allocate(needed * kLayerVertexBytes, GX2_VERTEX_BUFFER_ALIGNMENT));
            layer.capacity = layer.vertices ? needed : 0;
            if (!layer.vertices)
                return;
        }
        float width = screenWidth[screen];
        float height = screenHeight[screen];
        uint8_t* out = layer.vertices;
        for (size_t index = 0; index < quads.size(); ++index) {
            auto& quad = quads[index];
            for (auto& corner : quad.corners) {
                float x = left + corner.x * scaleX;
                float y = top + corner.y * scaleY;
                const float position[4] = { x / width * 2 - 1, 1 - y / height * 2, corner.u, corner.v };
                const uint32_t colors[3] = { corner.color, quad.black, quad.white };
                // A pattern's x and y are how many of its textures go across the screen and down.
                // One that's turned, scaled or moved gets read at the corners' own places, as a
                // second map that multiplies the texel. A second map's x and y are its combines.
                const bool pattern = quad.projected && quad.projectedTile > 0;
                const bool placed = pattern && !identityMatrix(quad.projectedMatrix);
                const bool second = quad.projected && (quad.secondCoords || placed);
                float second2[2] = { corner.u2, corner.v2 };
                if (placed)
                    patternAt(x, y, width, height, quad.projectedTile, quad.projectedMatrix, second2[0], second2[1]);
                const float projection[3] = { second ? (placed ? 0 : static_cast<float>(quad.secondColor))
                        : pattern ? width / quad.projectedTile : quad.warp ? quad.warpScaleU : 0,
                    second ? (placed ? 0 : static_cast<float>(quad.secondAlpha)) : pattern ? height / quad.projectedTile : quad.warp ? quad.warpScaleV : 0,
                    second ? 4.0f : pattern ? 3.0f : quad.projected ? (quad.projectedAdd ? 2.0f : 1.0f) : 0 };
                memcpy(out, position, sizeof(position));
                memcpy(out + sizeof(position), colors, sizeof(colors));
                memcpy(out + sizeof(position) + sizeof(colors), projection, sizeof(projection));
                memcpy(out + sizeof(position) + sizeof(colors) + sizeof(projection), second2, sizeof(second2));
                out += kLayerVertexBytes;
            }
            if (!layer.runs.empty() && layer.runs.back().drawsLike(quad))
                layer.runs.back().count += 4;
            else {
                layer.runs.push_back({ quad.texture, quad.wrapU, quad.wrapV, quad.blend, quad.alphaTest, quad.alphaRef, quad.projected,
                    quad.projectedWrapU, quad.projectedWrapV, quad.warp, static_cast<uint32_t>(index * 4), 4 });
            }
        }
        if (needed)
            invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, layer.vertices, needed * kLayerVertexBytes);
    }

    TextureId addLayerTexture(const GX2Texture& texture, bool owned = true)
    {
        std::lock_guard<std::mutex> locker(layerLock);
        TextureId id = nextTexture++;
        layerTextures[id] = { texture, owned, owned };
        return id;
    }

    // At the start of a frame, with the one before done on the GPU: the memory of textures taken
    // away since goes, and a screen whose app handed over new quads gets them made into vertices.
    void takeLayers()
    {
        lockCounted(layerLock);
        std::lock_guard<std::mutex> locker(layerLock, std::adopt_lock);
        for (void* image : removedImages)
            release(image);
        removedImages.clear();
        bool any = false;
        for (int screen : { kTV, kDRC }) {
            auto& layer = layers[screen];
            if (layer.handedOver) {
                layer.handedOver = false;
                any = true;
                buildLayer(layer, screen, layer.pending);
                layer.pending.clear();
            }
            auto& cursors = cursorLayers[screen];
            if (cursors.handedOver) {
                cursors.handedOver = false;
                buildLayer(cursors, screen, cursors.pending);
                cursors.pending.clear();
            }
        }
        if (any && layerBoxHandedOver) {
            layerBoxHandedOver = false;
            layerBox = pendingLayerBox;
            layerBoxRect = pendingLayerBoxRect;
        }
    }

    // With the painted page a frame took, holding its lock: the quads and their box that came with
    // it, and for the trace, where its hole is.
    void takePageQuads()
    {
        if (pageQuadsHandedOver) {
            pageQuadsHandedOver = false;
            pageQuads = std::move(pendingPageQuads);
            pendingPageQuads.clear();
            pageBox = pendingPageBox;
            pageBoxRect = pendingPageBoxRect;
            pageLayerStale[kTV] = pageLayerStale[kDRC] = true;
        }
        holeApart = syncTrace && paintedVideo ? holeApartFrom(paintedVideoRect) : -1;
    }

    // Each screen's page quads as vertices, again when new ones came or the page moved there.
    void placePageQuads(const Rect drawn[2])
    {
        for (int screen : { kTV, kDRC }) {
            const Rect& at = drawn[screen];
            const Rect& was = pageLayerAt[screen];
            if (!pageLayerStale[screen] && at.x == was.x && at.y == was.y && at.width == was.width && at.height == was.height)
                continue;
            pageLayerStale[screen] = false;
            pageLayerAt[screen] = at;
            if (at.width)
                buildLayer(pageLayers[screen], screen, pageQuads, at.x, at.y, static_cast<float>(at.width) / page.width(),
                    static_cast<float>(at.height) / page.height());
            else
                pageLayers[screen].runs.clear();
        }
    }

    // How far the painted page's see-through hole is from box. The frame holds the page's lock, so
    // nothing paints meanwhile.
    int holeApartFrom(const Rect& box) const
    {
        return Present::holeApart(page.pixels(), page.stride() / 4, page.width(), page.height(), box);
    }

    // One frame that drew the video box, for the trace.
    void countSync(bool fromSource)
    {
        auto& window = syncWindow;
        ++window.frames;
        if (edgesApart(videoRect, syncBoxBefore))
            ++window.moved;
        syncBoxBefore = videoRect;
        if (fromSource || holeApart == -1)
            ++window.unchecked;
        else if (holeApart == Present::kNoHole)
            ++window.noHole;
        else
            countApart(window.picture, pictureRun, holeApart);
        const Rect* controls = !fromSource && !pageQuads.empty() && pageBox ? &pageBoxRect : layerBox ? &layerBoxRect : nullptr;
        if (controls)
            countApart(window.controls, controlsRun, edgesApart(*controls, videoRect));
        else
            ++window.noControls;
    }

    // The blends a layer quad draws with. Alpha keeps what the page left in Add and Multiply, goes
    // over it in Over and Premultiplied, and takes its place in Replace.
    void setLayerBlend(LayerBlend blend)
    {
        switch (blend) {
        case LayerBlend::Add:
            GX2SetBlendControl(GX2_RENDER_TARGET_0, GX2_BLEND_MODE_SRC_ALPHA, GX2_BLEND_MODE_ONE, GX2_BLEND_COMBINE_MODE_ADD, TRUE,
                GX2_BLEND_MODE_ZERO, GX2_BLEND_MODE_ONE, GX2_BLEND_COMBINE_MODE_ADD);
            return;
        case LayerBlend::Multiply:
            GX2SetBlendControl(GX2_RENDER_TARGET_0, GX2_BLEND_MODE_ZERO, GX2_BLEND_MODE_SRC_COLOR, GX2_BLEND_COMBINE_MODE_ADD, TRUE,
                GX2_BLEND_MODE_ZERO, GX2_BLEND_MODE_ONE, GX2_BLEND_COMBINE_MODE_ADD);
            return;
        case LayerBlend::Premultiplied:
            GX2SetBlendControl(GX2_RENDER_TARGET_0, GX2_BLEND_MODE_ONE, GX2_BLEND_MODE_INV_SRC_ALPHA, GX2_BLEND_COMBINE_MODE_ADD, TRUE,
                GX2_BLEND_MODE_ONE, GX2_BLEND_MODE_INV_SRC_ALPHA, GX2_BLEND_COMBINE_MODE_ADD);
            return;
        case LayerBlend::Replace:
            GX2SetBlendControl(GX2_RENDER_TARGET_0, GX2_BLEND_MODE_ONE, GX2_BLEND_MODE_ZERO, GX2_BLEND_COMBINE_MODE_ADD, TRUE,
                GX2_BLEND_MODE_ONE, GX2_BLEND_MODE_ZERO, GX2_BLEND_COMBINE_MODE_ADD);
            return;
        case LayerBlend::Over:
            break;
        }
        GX2SetBlendControl(GX2_RENDER_TARGET_0, GX2_BLEND_MODE_SRC_ALPHA, GX2_BLEND_MODE_INV_SRC_ALPHA, GX2_BLEND_COMBINE_MODE_ADD, TRUE,
            GX2_BLEND_MODE_ONE, GX2_BLEND_MODE_INV_SRC_ALPHA, GX2_BLEND_COMBINE_MODE_ADD);
    }

    // Once the frame is done on the GPU: the times between its timestamps.
    void takeGPUTimes()
    {
        DCInvalidateRange(stamps, kStampBytes);
        auto micros = [this](Stamp from, Stamp to) -> uint32_t {
            OSTime start = GX2GPUTimeToCPUTime(stamps[from]);
            OSTime end = GX2GPUTimeToCPUTime(stamps[to]);
            return end > start ? OSTicksToMicroseconds(end - start) : 0;
        };
        gpuTimes = { micros(kTVLayer, kTVLayerDone), micros(kDRCLayer, kDRCLayerDone), micros(kFrameStart, kFrameDone),
            micros(kDRCPage, kDRCLayer) };
    }

    // A layer over what the frame has drawn so far, run by run, then the blend and alpha test the
    // rest of the frame draws with.
    void drawLayer(const Layer& layer)
    {
        if (layer.runs.empty())
            return;
        GX2SetFetchShader(&layerShader.fetchShader);
        GX2SetVertexShader(layerShader.vertexShader);
        GX2SetPixelShader(layerShader.pixelShader);
        GX2SetColorControl(GX2_LOGIC_OP_COPY, 0x01, FALSE, TRUE);
        GX2SetAttribBuffer(0, layer.capacity * kLayerVertexBytes, kLayerVertexBytes, layer.vertices);
        lockCounted(layerLock);
        std::lock_guard<std::mutex> locker(layerLock, std::adopt_lock);
        // The texture with that id, white for none, null for one taken away.
        auto find = [this](TextureId id) -> const GX2Texture* {
            if (!id)
                return &whiteTexel;
            auto found = layerTextures.find(id);
            if (found == layerTextures.end())
                return nullptr;
            auto& added = found->second;
            if (added.fresh) {
                invalidate(GX2_INVALIDATE_MODE_TEXTURE, added.texture.surface.image, added.texture.surface.imageSize);
                added.fresh = false;
            }
            return &added.texture;
        };
        for (auto& run : layer.runs) {
            const GX2Texture* texture = find(run.texture);
            const GX2Texture* projected = find(run.projected);
            const GX2Texture* warp = find(run.warp);
            if (!texture || !projected || !warp)
                continue;
            GX2SetPixelTexture(texture, 0);
            GX2SetPixelSampler(&layerSamplers[static_cast<int>(run.wrapU)][static_cast<int>(run.wrapV)], 0);
            GX2SetPixelTexture(projected, 1);
            GX2SetPixelSampler(&layerSamplers[static_cast<int>(run.projectedWrapU)][static_cast<int>(run.projectedWrapV)], 1);
            GX2SetPixelTexture(warp, 2);
            GX2SetPixelSampler(&layerSamplers[0][0], 2);
            setLayerBlend(run.blend);
            GX2SetAlphaTest(run.alphaTest != LayerAlphaTest::Always, compareFunction(run.alphaTest), run.alphaRef);
            draw(GX2_PRIMITIVE_MODE_QUADS, run.count, run.first);
        }
        GX2SetAlphaTest(FALSE, GX2_COMPARE_FUNC_ALWAYS, 0.0f);
        GX2SetBlendControl(GX2_RENDER_TARGET_0, GX2_BLEND_MODE_ONE, GX2_BLEND_MODE_INV_SRC_ALPHA, GX2_BLEND_COMBINE_MODE_ADD, TRUE,
            GX2_BLEND_MODE_ONE, GX2_BLEND_MODE_INV_SRC_ALPHA, GX2_BLEND_COMBINE_MODE_ADD);
    }

    // swkbd with the language and region from env.txt, English and USA unset.
    bool makeKeyboard()
    {
        FSInit();
        keyboardClient = static_cast<FSClient*>(allocate(sizeof(FSClient), 64));
        keyboardMemory = allocate(nn::swkbd::GetWorkMemorySize(0), 64);
        if (!keyboardClient || !keyboardMemory) {
            OSReport("Present::Screen: no room for the keyboard\n");
            freeKeyboard();
            return false;
        }
        if (FSAddClient(keyboardClient, FS_ERROR_FLAG_ALL) < 0) {
            OSReport("Present::Screen: the keyboard's file client wouldn't register\n");
            freeKeyboard();
            return false;
        }
        OSReport("Present::Screen: the keyboard takes %u KiB\n", static_cast<unsigned>(nn::swkbd::GetWorkMemorySize(0) / 1024));
        keyboardLocale = KeyboardLocale::fromEnvironment();
        OSReport("Present::Screen: KEYBOARD_LANGUAGE=%s, KEYBOARD_REGION=%s, the keyboard is %s for %s%s%s\n",
            getenv("KEYBOARD_LANGUAGE") ? getenv("KEYBOARD_LANGUAGE") : "(unset)",
            getenv("KEYBOARD_REGION") ? getenv("KEYBOARD_REGION") : "(unset)",
            KeyboardLocale::languageName(keyboardLocale.language), KeyboardLocale::regionName(keyboardLocale.region),
            keyboardLocale.refused ? ": " : "", keyboardLocale.refused ? keyboardLocale.note.c_str() : "");
        nn::swkbd::CreateArg create;
        create.workMemory = keyboardMemory;
        create.regionType = static_cast<nn::swkbd::RegionType>(keyboardLocale.region);
        create.fsClient = keyboardClient;
        if (!nn::swkbd::Create(create)) {
            OSReport("Present::Screen: the keyboard wouldn't start\n");
            FSDelClient(keyboardClient, FS_ERROR_FLAG_ALL);
            freeKeyboard();
            return false;
        }
        keyboardMade = true;
        return true;
    }

    // The frame's time in Calc and in the calcs run inline, about once a second while the keyboard is
    // up. The line goes out with the keyboard's others.
    void noteKeyboardCalc(OSTime calc, OSTime inlineCalcs)
    {
        OSTime now = OSGetSystemTime();
        if (!keyboardCalcLineAt)
            keyboardCalcLineAt = now;
        ++keyboardCalcFrames;
        keyboardCalcTicks += calc;
        keyboardCalcMost = std::max(keyboardCalcMost, calc);
        keyboardInlineTicks += inlineCalcs;
        keyboardInlineMost = std::max(keyboardInlineMost, inlineCalcs);
        if (OSTicksToMilliseconds(now - keyboardCalcLineAt) < 1000)
            return;
        double frames = keyboardCalcFrames;
        char line[256];
        snprintf(line, sizeof(line),
            "keyboard: frame calc over %u frames: Calc %.2f ms on average, %.2f at most; font and prediction calcs %.2f on average, "
            "%.2f at most",
            static_cast<unsigned>(keyboardCalcFrames), OSTicksToMicroseconds(keyboardCalcTicks) / 1000.0 / frames,
            OSTicksToMicroseconds(keyboardCalcMost) / 1000.0, OSTicksToMicroseconds(keyboardInlineTicks) / 1000.0 / frames,
            OSTicksToMicroseconds(keyboardInlineMost) / 1000.0);
        keyboardExtraLines.push_back(line);
        keyboardCalcFrames = 0;
        keyboardCalcTicks = keyboardCalcMost = keyboardInlineTicks = keyboardInlineMost = 0;
        keyboardCalcLineAt = now;
    }

    // One swkbd call that runs on the frame and can block it: how long it took, and how much of that
    // the SD writer had the card, with what it is on at the end. Every call goes in the log, since
    // they are a few a minute.
    void noteKeyboardCall(const char* call, OSTime took, uint32_t writerMs)
    {
        const char* busy = wiiu_writer_busy();
        char line[200];
        snprintf(line, sizeof(line), "keyboard: %s took %u ms, the SD writer had the card for %u ms of it, %s", call,
            static_cast<unsigned>(OSTicksToMilliseconds(took)), static_cast<unsigned>(writerMs), busy ? busy : "idle at the end");
        keyboardExtraLines.push_back(line);
    }

    // Times a swkbd call that runs on the frame, for the life of the object.
    struct KeyboardCallTimer {
        State& owner;
        const char* call;
        OSTime start { OSGetSystemTime() };
        uint32_t writerStart { wiiu_writer_busy_ms() };
        KeyboardCallTimer(State& o, const char* c)
            : owner(o)
            , call(c)
        {
        }
        ~KeyboardCallTimer() { owner.noteKeyboardCall(call, OSGetSystemTime() - start, wiiu_writer_busy_ms() - writerStart); }
    };

    void freeKeyboard()
    {
        if (keyboardMade) {
            nn::swkbd::Destroy();
            FSDelClient(keyboardClient, FS_ERROR_FLAG_ALL);
            keyboardMade = false;
        }
        release(keyboardMemory);
        release(keyboardClient);
        keyboardMemory = nullptr;
        keyboardClient = nullptr;
    }

    // swkbd's draw on a screen, its time going into the frame's keyboard time.
    void drawKeyboard(GX2ColorBuffer& buffer, void (*draw)())
    {
        OSTime start = OSGetSystemTime();
        drawKeyboardAs(buffer, draw);
        frameKeyboardDraw += OSGetSystemTime() - start;
    }

    // Through the sRGB view of the buffer unless KEYBOARD_SRGB=0. The format goes back before the
    // scan copy.
    void drawKeyboardAs(GX2ColorBuffer& buffer, void (*draw)())
    {
        if (!keyboardSRGBDecided) {
            keyboardSRGBDecided = true;
            const char* value = getenv("KEYBOARD_SRGB");
            keyboardSRGB = keyboardSwitchOn(value);
            OSReport("Present::Screen: KEYBOARD_SRGB=%s, the keyboard draws into %s\n", value ? value : "(unset)",
                keyboardSRGB ? "an sRGB view" : "the UNORM buffer");
        }
        if (!keyboardSRGB) {
            draw();
            return;
        }
        GX2SurfaceFormat unorm = buffer.surface.format;
        buffer.surface.format = GX2_SURFACE_FORMAT_SRGB_R8_G8_B8_A8;
        GX2InitColorBufferRegs(&buffer);
        GX2SetColorBuffer(&buffer, GX2_RENDER_TARGET_0);
        draw();
        buffer.surface.format = unorm;
        GX2InitColorBufferRegs(&buffer);
        GX2SetColorBuffer(&buffer, GX2_RENDER_TARGET_0);
    }

    nn::swkbd::State keyboardState()
    {
        if (!keyboardMade)
            return nn::swkbd::State::Hidden;
        return keyboardKeys ? nn::swkbd::GetStateKeyboard() : nn::swkbd::GetStateInputForm();
    }

    bool keyboardVisible() { return keyboardState() != nn::swkbd::State::Hidden; }

    // swkbd for KeyboardFlow, with the sample this frame runs it on.
    struct Swkbd {
        State& owner;
        VPADStatus sample {};
        KPADStatus kpad[4] {};
        // The owner's keyboardTrace as of this frame.
        std::function<void(const std::string&)> trace {};
        // Set by an OK, so the text read for it is traced and the live reads aren't.
        bool answering { false };

        // A line before a swkbd call and one after it, with lengths and settings and never the
        // text, so a console that hangs inside swkbd leaves the step in the log.
        __attribute__((format(printf, 2, 3))) void note(const char* format, ...)
        {
            if (!keyboardTraceOn())
                return;
            char line[256];
            va_list arguments;
            va_start(arguments, format);
            vsnprintf(line, sizeof(line), format, arguments);
            va_end(arguments);
            if (trace)
                trace(line);
            else
                OSReport("Present::Screen: %s\n", line);
        }

        uint32_t take(bool fresh)
        {
            sample = owner.keyboardSample;
            // A sample counts once, so a press doesn't land twice when the app reads the GamePad
            // more slowly than the frames go.
            if (!fresh)
                sample.trigger = sample.release = 0;
            return sample.hold;
        }
        bool read(uint32_t& hold, bool& touched)
        {
            VPADStatus own;
            VPADReadError error;
            if (VPADRead(VPAD_CHAN_0, &own, 1, &error) <= 0 || error != VPAD_READ_SUCCESS)
                return false;
            // Presses and releases against the last sample the keyboard ran on, since reads in
            // between took the samples VPAD's own came from.
            own.trigger |= own.hold & ~sample.hold;
            own.release |= sample.hold & ~own.hold;
            sample = own;
            hold = own.hold;
            touched = own.tpNormal.touched;
            return true;
        }
        void lift()
        {
            sample.tpNormal.touched = 0;
            sample.release = sample.hold;
            sample.hold = sample.trigger = 0;
        }
        bool appear(const KeyboardAsk& ask)
        {
            if (!owner.keyboardMade && !make())
                return false;
            OSReport("Present::Screen: keyboard opens in %s for %s\n", KeyboardLocale::languageName(owner.keyboardLocale.language),
                KeyboardLocale::regionName(owner.keyboardLocale.region));
            owner.keyboardRemoteFrames = 0;
            owner.keyboardText = toUTF16(ask.text);
            owner.keyboardHint = toUTF16(ask.hint);
            owner.keyboardOk = toUTF16(ask.ok);
            nn::swkbd::AppearArg appear;
            appear.keyboardArg.configArg.languageType = static_cast<nn::swkbd::LanguageType>(owner.keyboardLocale.language);
            appear.inputFormArg.initialText = owner.keyboardText.c_str();
            appear.inputFormArg.hintText = owner.keyboardHint.c_str();
            appear.inputFormArg.maxTextLength = swkbdMaxLength(ask.maxLength);
            appear.inputFormArg.passwordMode = ask.password ? nn::swkbd::PasswordMode::Fade : nn::swkbd::PasswordMode::Clear;
            appear.inputFormArg.higlightInitialText = ask.selectText;
            appear.inputFormArg.showCopyPasteButtons = ask.copyPaste;
            appear.keyboardArg.configArg.showWordSuggestions = ask.predict && !ask.password;
            if (!owner.keyboardOk.empty())
                appear.keyboardArg.configArg.okString = owner.keyboardOk.c_str();
            owner.keyboardOnTV = ask.tv;
            owner.keyboardKeys = false;
            note("keyboard: swkbd AppearInputForm, max length %d (field %d), initial %u units, hint %u units, OK label %u units, password %d, predict %d, select %d, copy and paste %d, tv %d",
                static_cast<int>(appear.inputFormArg.maxTextLength), ask.maxLength, static_cast<unsigned>(owner.keyboardText.size()),
                static_cast<unsigned>(owner.keyboardHint.size()), static_cast<unsigned>(owner.keyboardOk.size()), ask.password ? 1 : 0,
                appear.keyboardArg.configArg.showWordSuggestions ? 1 : 0, ask.selectText ? 1 : 0, ask.copyPaste ? 1 : 0, ask.tv ? 1 : 0);
            bool shown;
            {
                KeyboardCallTimer timer { owner, "AppearInputForm" };
                shown = nn::swkbd::AppearInputForm(appear);
            }
            note("keyboard: swkbd AppearInputForm -> %d", shown ? 1 : 0);
            return shown;
        }
        bool make()
        {
            note("keyboard: swkbd Create, work memory %u KiB", static_cast<unsigned>(nn::swkbd::GetWorkMemorySize(0) / 1024));
            bool made = owner.makeKeyboard();
            note("keyboard: swkbd Create -> %d", made ? 1 : 0);
            return made;
        }
        // The keys alone, typing into keysBuffer, with the field's own text on the page above.
        bool appearKeys(const KeyboardAsk& ask)
        {
            if (!owner.keyboardMade && !make())
                return false;
            owner.keyboardRemoteFrames = 0;
            std::u16string text = toUTF16(ask.text);
            if (!SwkbdKeys::fits(text.size()))
                return false;
            int units = SwkbdKeys::bufferUnits(ask.maxLength, text.size());
            owner.keysBuffer.assign(units, 0);
            owner.keysLimit = ask.maxLength > 0 ? ask.maxLength : -1;
            std::copy(text.begin(), text.end(), owner.keysBuffer.begin());
            owner.keysVtable = {};
            owner.keysVtable.dirty.fn = reinterpret_cast<uint32_t>(&keysDirty);
            owner.keysVtable.cursor.fn = reinterpret_cast<uint32_t>(&keysMoved);
            owner.keysReceiver = {};
            owner.keysReceiver.vtable = reinterpret_cast<uint32_t>(&owner.keysVtable);
            auto receiverArg = SwkbdKeys::receiverArg(reinterpret_cast<uint32_t>(&owner.keysReceiver),
                reinterpret_cast<uint32_t>(owner.keysBuffer.data()), units, ask.maxLength, text.size());
            owner.keyboardOk = toUTF16(ask.ok);
            nn::swkbd::KeyboardArg keyboard;
            keyboard.configArg.languageType = static_cast<nn::swkbd::LanguageType>(owner.keyboardLocale.language);
            keyboard.configArg.showWordSuggestions = ask.predict;
            if (!owner.keyboardOk.empty())
                keyboard.configArg.okString = owner.keyboardOk.c_str();
            memcpy(static_cast<void*>(&keyboard.receiverArg), &receiverArg, sizeof(receiverArg));
            owner.keyboardOnTV = ask.tv;
            owner.keyboardKeys = true;
            note("keyboard: swkbd AppearKeyboard, buffer %d units, limit %d (field %d), cursor %d, OK label %u units, predict %d, tv %d",
                units, static_cast<int>(receiverArg.charLimit), ask.maxLength, static_cast<int>(receiverArg.cursor),
                static_cast<unsigned>(owner.keyboardOk.size()), ask.predict ? 1 : 0, ask.tv ? 1 : 0);
            bool appeared;
            {
                KeyboardCallTimer timer { owner, "AppearKeyboard" };
                appeared = nn::swkbd::AppearKeyboard(keyboard);
            }
            if (!appeared) {
                note("keyboard: swkbd AppearKeyboard -> 0");
                owner.keyboardKeys = false;
                return false;
            }
            note("keyboard: swkbd AppearKeyboard -> 1, SetReceiver and SetCursorPos next");
            // The receiver again once they're up, then the cursor at the end of the text.
            nn::swkbd::ReceiverArg again;
            memcpy(static_cast<void*>(&again), &receiverArg, sizeof(receiverArg));
            nn::swkbd::SetReceiver(again);
            nn::swkbd::SetCursorPos(receiverArg.cursor);
            note("keyboard: swkbd SetCursorPos done");
            return true;
        }
        // The buffer handed to swkbd again after the app changed it, with the cursor at the end.
        int keysEnd()
        {
            int units = static_cast<int>(owner.keysBuffer.size());
            int end = SwkbdKeys::length(owner.keysBuffer.data(), units);
            auto receiverArg = SwkbdKeys::receiverArg(reinterpret_cast<uint32_t>(&owner.keysReceiver),
                reinterpret_cast<uint32_t>(owner.keysBuffer.data()), units, owner.keysLimit, end);
            nn::swkbd::ReceiverArg again;
            memcpy(static_cast<void*>(&again), &receiverArg, sizeof(receiverArg));
            nn::swkbd::SetReceiver(again);
            nn::swkbd::SetCursorPos(end);
            return end;
        }
        int paste(const std::string& text, bool replace)
        {
            if (!owner.keyboardMade || !owner.keyboardKeys)
                return 0;
            int put = SwkbdKeys::paste(owner.keysBuffer.data(), static_cast<int>(owner.keysBuffer.size()), owner.keysLimit, toUTF16(text), replace);
            keysEnd();
            return put;
        }
        // All the text selected, through the receiver arg's select-from and cursor like the stock
        // browser's own fields, so swkbd takes the buffer again with it. A range the text can't
        // have is logged and dropped.
        int selectAll()
        {
            if (!owner.keyboardMade || !owner.keyboardKeys)
                return 0;
            int units = static_cast<int>(owner.keysBuffer.size());
            SwkbdKeys::Selection all;
            if (!SwkbdKeys::selectAll(owner.keysBuffer.data(), units, all)) {
                OSReport("Present::Screen: select all dropped, %d units of text in a buffer of %d\n",
                    SwkbdKeys::length(owner.keysBuffer.data(), units), units);
                return 0;
            }
            auto receiverArg = SwkbdKeys::receiverArg(reinterpret_cast<uint32_t>(&owner.keysReceiver),
                reinterpret_cast<uint32_t>(owner.keysBuffer.data()), units, owner.keysLimit, static_cast<size_t>(all.cursor));
            receiverArg.selectFrom = all.from;
            nn::swkbd::ReceiverArg again;
            memcpy(static_cast<void*>(&again), &receiverArg, sizeof(receiverArg));
            nn::swkbd::SetReceiver(again);
            OSReport("Present::Screen: keys select %d to %d through the receiver\n", all.from, all.cursor);
            return all.cursor;
        }
        void disappear()
        {
            if (!owner.keyboardMade)
                return;
            if (owner.keyboardKeys) {
                auto& receiver = owner.keysReceiver;
                OSReport("Present::Screen: the keys go, %u changes (last %d to %d), %u cursor moves\n",
                    static_cast<unsigned>(receiver.dirties), static_cast<int>(receiver.lastFrom), static_cast<int>(receiver.lastTo),
                    static_cast<unsigned>(receiver.moves));
                note("keyboard: swkbd DisappearKeyboard");
                {
                    KeyboardCallTimer timer { owner, "DisappearKeyboard" };
                    nn::swkbd::DisappearKeyboard();
                }
            } else {
                note("keyboard: swkbd DisappearInputForm");
                {
                    KeyboardCallTimer timer { owner, "DisappearInputForm" };
                    nn::swkbd::DisappearInputForm();
                }
            }
            note("keyboard: swkbd Disappear done");
        }
        int state() { return owner.keyboardMade ? static_cast<int>(owner.keyboardState()) : KeyboardFlow::kHidden; }
        void calc()
        {
            if (!owner.keyboardMade)
                return;
            VPADGetTPCalibratedPoint(VPAD_CHAN_0, &sample.tpNormal, &sample.tpNormal);
            nn::swkbd::ControllerInfo controllers;
            controllers.vpad = &sample;
            // The first frame after the keyboard appears only drains what the remotes pressed before it.
            bool drain = owner.keyboardRemoteFrames == 0;
            uint32_t heard = 0;
            bool remotes = owner.keyboardRemotes.with([&](auto& status) {
                for (int channel = 0; channel < 4; ++channel) {
                    if (!status(channel, kpad[channel]))
                        continue;
                    heard |= 1u << channel;
                    if (!drain)
                        controllers.kpad[channel] = &kpad[channel];
                }
            });
            if (remotes) {
                if (heard != owner.keyboardRemoteChannels || drain) {
                    owner.keyboardRemoteChannels = heard;
                    OSReport("Present::Screen: the keyboard hears remote channels 0x%x%s\n", static_cast<unsigned>(heard),
                        drain ? ", first frame drained" : "");
                }
                ++owner.keyboardRemoteFrames;
            }
            OSTime start = OSGetSystemTime();
            nn::swkbd::Calc(controllers);
            OSTime calcDone = OSGetSystemTime();
            if (nn::swkbd::IsNeedCalcSubThreadFont())
                nn::swkbd::CalcSubThreadFont();
            if (nn::swkbd::IsNeedCalcSubThreadPredict())
                nn::swkbd::CalcSubThreadPredict();
            owner.noteKeyboardCalc(calcDone - start, OSGetSystemTime() - calcDone);
        }
        bool decidedOk()
        {
            if (!owner.keyboardMade)
                return false;
            if (!owner.keyboardKeys) {
                answering = nn::swkbd::IsDecideOkButton(nullptr);
                if (answering)
                    note("keyboard: swkbd decided OK on the input form");
                return answering;
            }
            // OK, or Enter typed into the buffer. Words still being picked go in first.
            if (!nn::swkbd::IsDecideOkButton(nullptr) && !keysTyped().enter)
                return false;
            answering = true;
            note("keyboard: swkbd decided OK on the keys, ConfirmUnfixAll next");
            nn::swkbd::ConfirmUnfixAll();
            note("keyboard: swkbd ConfirmUnfixAll done");
            return true;
        }
        bool decidedCancel()
        {
            bool cancel = owner.keyboardMade && nn::swkbd::IsDecideCancelButton(nullptr);
            if (cancel)
                note("keyboard: swkbd decided cancel");
            return cancel;
        }
        std::string text()
        {
            if (!owner.keyboardMade)
                return std::string();
            if (owner.keyboardKeys) {
                auto typed = keysTyped();
                if (std::exchange(answering, false))
                    note("keyboard: the keys' buffer holds %u units", static_cast<unsigned>(typed.text.size()));
                return toUTF8(typed.text.c_str());
            }
            if (!std::exchange(answering, false))
                return toUTF8(nn::swkbd::GetInputFormString());
            note("keyboard: swkbd GetInputFormString next");
            const char16_t* form = nn::swkbd::GetInputFormString();
            std::string text = toUTF8(form);
            note("keyboard: swkbd GetInputFormString -> %s, %u bytes", form ? "text" : "null", static_cast<unsigned>(text.size()));
            return text;
        }
        SwkbdKeys::Typed keysTyped()
        {
            return SwkbdKeys::read(owner.keysBuffer.data(), static_cast<int>(owner.keysBuffer.size()));
        }
    };

    // Brings the keyboard up or down as asked, runs it on the GamePad's latest sample, and takes
    // its answer. Once a frame, before drawing.
    void runKeyboard()
    {
        Swkbd keyboard { *this };
        bool busy = false;
        {
            std::lock_guard<std::mutex> locker(keyboardLock);
            keyboard.trace = keyboardTrace;
            busy = keyboardFlow.busy();
        }
        if (keyboardPrepare.exchange(false) && !keyboardMade && !busy) {
            keyboard.note("keyboard: made ahead of the first ask");
            keyboard.make();
        }
        keyboardFlow.frame(OSTicksToMilliseconds(OSGetSystemTime()), keyboard, keyboardLock);
        auto lines = keyboardFlow.takeLines();
        for (auto& extra : keyboardExtraLines)
            lines.push_back(std::move(extra));
        keyboardExtraLines.clear();
        if (lines.empty())
            return;
        std::function<void(const std::string&)> log;
        {
            std::lock_guard<std::mutex> locker(keyboardLock);
            log = keyboardLog;
        }
        for (auto& line : lines) {
            if (log)
                log(line);
            else
                OSReport("Present::Screen: %s\n", line.c_str());
        }
    }

    // A frame while the cover is up: black and the cover's quads on both screens when they changed,
    // otherwise only a wait for vsync. False while there's no cover.
    bool coverFrame()
    {
        bool changed = false;
        {
            std::lock_guard<std::mutex> locker(coverLock);
            if (!coverUp)
                return false;
            if (coverHandedOver) {
                coverHandedOver = false;
                changed = true;
                for (int screen : { kTV, kDRC }) {
                    buildLayer(covers[screen], screen, pendingCover[screen]);
                    pendingCover[screen].clear();
                }
            }
            changed = changed || std::exchange(coverRedraw, false);
        }
        runKeyboard();
        if (!changed) {
            GX2WaitForVsync();
            return true;
        }
        std::unique_lock<std::mutex> gpu(gpuLock);
        gpuHolder = this;
        OSTime drawStart = OSGetSystemTime();
        uint64_t ranAtStart = ranBefore();
        setContext(tvContext);
        takeLayers();
        beginScreen(tvContext, tvBuffer);
        drawLayer(covers[kTV]);
        GX2CopyColorBufferToScanBuffer(&tvBuffer, GX2_SCAN_TARGET_TV);
        ++frameDraws;
        beginScreen(drcContext, drcBuffer);
        drawLayer(covers[kDRC]);
        GX2CopyColorBufferToScanBuffer(&drcBuffer, GX2_SCAN_TARGET_DRC);
        ++frameDraws;
        GX2SwapScanBuffers();
        GX2Flush();
        countFrame(OSTicksToMicroseconds(OSGetSystemTime() - drawStart) / 1000.0, ranAtStart);
        OSTime submitted = GX2GetLastSubmittedTimeStamp();
        gpu.unlock();
        GX2WaitTimeStamp(submitted);
        if (!bootHolds[kTV].on() || !bootHolds[kDRC].on())
            screensOn({ true, true });
        return true;
    }

    // After a swap: brings on each screen its hold says, once that swap has flipped, so its boot
    // screen goes straight to the frame. A screen that came on with the boot picture is on already,
    // and a step only lets the picture go.
    void screensOn(std::array<bool, 2> content)
    {
        double now = OSTicksToMicroseconds(OSGetSystemTime()) / 1000.0;
        BootHold::Step steps[2];
        bool enable[2] {};
        for (int screen : { kTV, kDRC }) {
            BootHold& hold = bootHolds[screen];
            steps[screen] = hold.drawn(content[screen], now, lastFrameDraws);
            enable[screen] = steps[screen] != BootHold::Step::None && !hold.pictured();
            if (steps[screen] == BootHold::Step::None && !hold.on() && hold.heldFrames() == 1)
                OSReport("Present::Screen: boot screen held on the %s, it stays off until a frame has something on it\n",
                    screen == kTV ? "TV" : "GamePad");
        }
        if (steps[kTV] == BootHold::Step::None && steps[kDRC] == BootHold::Step::None)
            return;
        if (enable[kTV] || enable[kDRC]) {
            waitForFlip();
            std::lock_guard<std::mutex> gpu(gpuLock);
            gpuHolder = this;
            if (enable[kTV])
                GX2SetTVEnable(TRUE);
            if (enable[kDRC])
                GX2SetDRCEnable(TRUE);
        }
        for (int screen : { kTV, kDRC }) {
            const char* name = screen == kTV ? "TV" : "GamePad";
            const BootHold& hold = bootHolds[screen];
            char line[160];
            if (releaseLine(line, sizeof(line), name, steps[screen], hold, now))
                OSReport("Present::Screen: %s\n", line);
            if (steps[screen] != BootHold::Step::None)
                dropBootImage(screen);
        }
    }

    // Waits for the last swap to flip, up to ten vsyncs.
    void waitForFlip()
    {
        uint32_t swapCount, flipCount;
        OSTime lastFlip, lastVsync;
        for (int waits = 0; waits < 10; ++waits) {
            GX2GetSwapStatus(&swapCount, &flipCount, &lastFlip, &lastVsync);
            if (flipCount >= swapCount)
                break;
            GX2WaitForVsync();
        }
    }

    // The screen's boot picture, once a frame has drawn past it. The GPU is done with it: this runs
    // after the frame's wait, and the texture's memory goes at the next frame's takeLayers().
    void dropBootImage(int screen)
    {
        bootLayers[screen].runs.clear();
        if (!bootTextures[screen])
            return;
        std::lock_guard<std::mutex> locker(layerLock);
        auto found = layerTextures.find(bootTextures[screen]);
        if (found != layerTextures.end()) {
            if (found->second.owned)
                removedImages.push_back(found->second.texture.surface.image);
            layerTextures.erase(found);
        }
        bootTextures[screen] = 0;
    }

    // The boot pictures as a frame of their own on the screens that have one, then both screens on.
    void bootFrame()
    {
        std::unique_lock<std::mutex> gpu(gpuLock);
        gpuHolder = this;
        OSTime drawStart = OSGetSystemTime();
        uint64_t ranAtStart = ranBefore();
        setContext(tvContext);
        beginScreen(tvContext, tvBuffer);
        drawLayer(bootLayers[kTV]);
        GX2CopyColorBufferToScanBuffer(&tvBuffer, GX2_SCAN_TARGET_TV);
        ++frameDraws;
        beginScreen(drcContext, drcBuffer);
        drawLayer(bootLayers[kDRC]);
        GX2CopyColorBufferToScanBuffer(&drcBuffer, GX2_SCAN_TARGET_DRC);
        ++frameDraws;
        GX2SwapScanBuffers();
        GX2Flush();
        countFrame(OSTicksToMicroseconds(OSGetSystemTime() - drawStart) / 1000.0, ranAtStart);
        OSTime submitted = GX2GetLastSubmittedTimeStamp();
        gpu.unlock();
        GX2WaitTimeStamp(submitted);
        waitForFlip();
        {
            std::lock_guard<std::mutex> locker(gpuLock);
            gpuHolder = this;
            for (int screen : { kTV, kDRC }) {
                if (!bootTextures[screen])
                    continue;
                bootHolds[screen].picture();
                if (screen == kTV)
                    GX2SetTVEnable(TRUE);
                else
                    GX2SetDRCEnable(TRUE);
            }
        }
    }

    // The display's buffers again after an acquire that couldn't take them, as acquireRetry paces
    // it. true once they're back.
    bool retryAcquire()
    {
        std::lock_guard<std::mutex> gpu(gpuLock);
        if (releasePending || !acquireRetry.due(consoleMs()))
            return false;
        gpuHolder = this;
        if (!acquire())
            return false;
        OSReport("Present::Screen: the display's buffers came back on try %u after the HOME menu\n", acquireRetry.tries());
        acquireRetry.reset();
        return true;
    }

    bool frame()
    {
        if (!started || releasePending)
            return false;
        if (!foreground && !retryAcquire())
            return false;
        // At most one swap waiting, so frames go out at vsync.
        uint32_t swapCount, flipCount;
        OSTime lastFlip, lastVsync;
        for (int waits = 0; waits < 10; ++waits) {
            GX2GetSwapStatus(&swapCount, &flipCount, &lastFlip, &lastVsync);
            if (flipCount >= swapCount)
                break;
            GX2WaitForVsync();
        }
        if (coverFrame())
            return true;
        // Read before anything is taken, so a change after this is seen by the next frame.
        uint32_t changesNow = changes.load(std::memory_order_acquire);

        std::unique_lock<std::mutex> gpu(gpuLock);
        gpuHolder = this;
        OSTime drawStart = OSGetSystemTime();
        uint64_t ranAtStart = ranBefore();
        // Whoever had the GPU before may have left its context state current, and the copies below
        // would land in it.
        setContext(tvContext);
        GX2SampleBottomGPUCycle(&stamps[kFrameStart]);
        // The page source and the keyboard's Calc aren't sending commands, so they stay out of the
        // frame's draw time.
        OSTime notDrawing = 0;
        // Whether a page or an overlay came in, which holds its lock until the frame is drawn.
        bool took = false;
        if (pageSource) {
            OSTime asked = OSGetSystemTime();
            PageFrame next;
            if (pageSource->pageFrame(next) && next.texture) {
                sourcePage = next;
                took = true;
            }
            notDrawing += OSGetSystemTime() - asked;
        } else if (page.take(frameDraws)) {
            took = true;
            pageShown = true;
            paintedVideo = pendingVideo;
            paintedVideoRect = pendingVideoRect;
            paintedVideoColor = pendingVideoColor;
            takePageQuads();
        }
        // The box goes with the page the frame draws.
        bool fromSource = pageSource && sourcePage.texture;
        video = fromSource ? sourcePage.video : paintedVideo;
        videoRect = fromSource ? sourcePage.videoRect : paintedVideoRect;
        videoColor = fromSource ? sourcePage.videoColor : paintedVideoColor;
        for (int screen : { kTV, kDRC }) {
            if (layouts[screen].overlay && overlays[screen].take(frameDraws)) {
                took = true;
                overlayShown[screen] = true;
            }
        }
        OSTime keyboardStart = OSGetSystemTime();
        runKeyboard();
        notDrawing += OSGetSystemTime() - keyboardStart;
        bool keyboard = keyboardVisible();
        updateFill();
        takeLayers();

        Rect drawn[2];
        Rect own[2];
        float zoom[2];
        {
            lockCounted(layoutLock);
            std::lock_guard<std::mutex> locker(layoutLock, std::adopt_lock);
            for (int screen : { kTV, kDRC }) {
                own[screen] = ownBox[screen];
                zoom[screen] = ownZoom[screen];
                ownBoxShown[screen] = own[screen].width > 0 && own[screen].height > 0;
                pageAlpha[screen] = askedAlpha[screen];
                drawnPage[screen] = drawn[screen] = ownBoxShown[screen] ? Rect { } : fitPage(screen, askedPage[screen]);
            }
        }
        for (int screen : { kTV, kDRC }) {
            const Rect& now = drawn[screen];
            Rect& was = reportedPage[screen];
            if (now.x != was.x || now.y != was.y || now.width != was.width || now.height != was.height) {
                was = now;
                OSReport("Present::Screen: page on the %s at %d,%d, %dx%d\n", screen == kTV ? "TV" : "GamePad", now.x, now.y, now.width,
                    now.height);
            }
        }
        bool anyPage = drawn[kTV].width || drawn[kDRC].width;
        bool anyOwn = ownBoxShown[kTV] || ownBoxShown[kDRC];
        bool moving = took || keyboard || pass || pageSource || syncTrace || (video && anyPage) || anyOwn;
        if (idleOn.load(std::memory_order_relaxed) && !idle.draw(changesNow, moving, OSTicksToMicroseconds(OSGetSystemTime()) / 1000.0)) {
            ++countWindow.skipped;
            clearFrame();
            gpu.unlock();
            GX2WaitForVsync();
            return false;
        }
        placePageQuads(drawn);
        if (syncTrace && video && anyPage)
            countSync(fromSource);
        // The picture only gets asked for when a screen shows a box.
        havePicture = false;
        if ((video && anyPage) || anyOwn) {
            // A source fills in only what its pictures use.
            picture = VideoFrame();
            havePicture = videoShaderLoaded && videoSource && videoSource->videoFrame(picture) && picture.luma && picture.chroma
                && (picture.format == PictureFormat::Nv12 || (yuvShaderLoaded && picture.cr)) && picture.width > 0
                && picture.height > 0;
            if (havePicture) {
                decideDownscale();
                // The decoder writes pictures where the GPU's texture cache can't see.
                invalidate(GX2_INVALIDATE_MODE_TEXTURE, picture.luma->surface.image, picture.luma->surface.imageSize);
                invalidate(GX2_INVALIDATE_MODE_TEXTURE, picture.chroma->surface.image, picture.chroma->surface.imageSize);
                if (picture.format == PictureFormat::Yuv420p) {
                    invalidate(GX2_INVALIDATE_MODE_TEXTURE, picture.cr->surface.image, picture.cr->surface.imageSize);
                    field = fieldPicker.next(picture.luma, picture.interlaced, picture.topFieldFirst);
                }
                logPictureLook();
            }
        }
        for (int screen : { kTV, kDRC }) {
            const Rect& at = drawn[screen];
            if (ownBoxShown[screen] && havePicture)
                placePicture(screen, own[screen].x, own[screen].y, own[screen].width, own[screen].height, zoom[screen], true);
            if (at.width) {
                placeQuad(screen, kPageQuad, at.x, at.y, at.x + at.width, at.y + at.height);
                if (video) {
                    auto box = Present::pageBoxOnScreen({ static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.width),
                                                            static_cast<float>(at.height) },
                        page.width(), page.height(),
                        { static_cast<float>(videoRect.x), static_cast<float>(videoRect.y), static_cast<float>(videoRect.width),
                            static_cast<float>(videoRect.height) });
                    placeQuad(screen, kBoxQuad, box.x, box.y, box.x + box.width, box.y + box.height);
                    if (havePicture)
                        placePicture(screen, box.x, box.y, box.width, box.height);
                }
            }
            if (layouts[screen].overlay)
                placeQuad(screen, kOverlayQuad, 0, 0, screenWidth[screen], screenHeight[screen]);
        }
        invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, quads, kQuads * kQuadBytes);

        // What each screen has on it past the clear. A screen the layout leaves dark takes the other's
        // while it holds its boot picture, so the picture doesn't wait out the timeout.
        std::array<bool, 2> content {};
        for (int screen : { kTV, kDRC }) {
            bool pagePicture = drawn[screen].width && pageAlpha[screen] > 0 && (fromSource || pageShown);
            bool keyboardHere = keyboard && (screen == kDRC || keyboardOnTV);
            content[screen] = pass || keyboardHere || pagePicture || ownBoxShown[screen] || !layers[screen].runs.empty()
                || !cursorLayers[screen].runs.empty() || (drawn[screen].width && !pageLayers[screen].runs.empty())
                || (layouts[screen].overlay && overlayShown[screen]);
        }
        for (int screen : { kTV, kDRC }) {
            if (bootHolds[screen].drawsPicture() && !content[screen] && !layouts[screen].page.width && !layouts[screen].overlay)
                content[screen] = content[1 - screen];
        }
        // The pass sets a context state of its own, and beginScreen puts the TV's back.
        if (pass) {
            frameDraws += pass->draw();
            ++frameContextStates;
        }
        // The keyboard draws last on each screen, over everything.
        beginScreen(tvContext, tvBuffer);
        if (bootHolds[kTV].drawsPicture())
            drawLayer(bootLayers[kTV]);
        if ((drawn[kTV].width || ownBoxShown[kTV]) && (content[kTV] || !bootHolds[kTV].drawsPicture()))
            drawPage(kTV);
        GX2SampleBottomGPUCycle(&stamps[kTVLayer]);
        if (drawn[kTV].width && !fromSource && pageAlpha[kTV] > 0)
            drawLayer(pageLayers[kTV]);
        drawLayer(layers[kTV]);
        GX2SampleBottomGPUCycle(&stamps[kTVLayerDone]);
        if (layouts[kTV].overlay)
            drawQuad(overlays[kTV].shown, kTV, kOverlayQuad, true);
        drawLayer(cursorLayers[kTV]);
        if (keyboard && keyboardOnTV)
            drawKeyboard(tvBuffer, nn::swkbd::DrawTV);
        GX2CopyColorBufferToScanBuffer(&tvBuffer, GX2_SCAN_TARGET_TV);
        ++frameDraws;

        beginScreen(drcContext, drcBuffer);
        GX2SampleBottomGPUCycle(&stamps[kDRCPage]);
        if (bootHolds[kDRC].drawsPicture())
            drawLayer(bootLayers[kDRC]);
        if ((drawn[kDRC].width || ownBoxShown[kDRC]) && (content[kDRC] || !bootHolds[kDRC].drawsPicture()))
            drawPage(kDRC);
        GX2SampleBottomGPUCycle(&stamps[kDRCLayer]);
        if (drawn[kDRC].width && !fromSource && pageAlpha[kDRC] > 0)
            drawLayer(pageLayers[kDRC]);
        drawLayer(layers[kDRC]);
        GX2SampleBottomGPUCycle(&stamps[kDRCLayerDone]);
        if (layouts[kDRC].overlay)
            drawQuad(overlays[kDRC].shown, kDRC, kOverlayQuad, true);
        drawLayer(cursorLayers[kDRC]);
        if (keyboard)
            drawKeyboard(drcBuffer, nn::swkbd::DrawDRC);
        GX2CopyColorBufferToScanBuffer(&drcBuffer, GX2_SCAN_TARGET_DRC);
        ++frameDraws;

        GX2SampleBottomGPUCycle(&stamps[kFrameDone]);
        for (int screen : { kTV, kDRC }) {
            if (havePicture && (ownBoxShown[screen] || (video && drawn[screen].width)))
                videoFrames[screen].fetch_add(1, std::memory_order_relaxed);
        }
        GX2SwapScanBuffers();
        GX2Flush();
        countFrame(OSTicksToMicroseconds(OSGetSystemTime() - drawStart - notDrawing) / 1000.0, ranAtStart);
        OSTime submitted = GX2GetLastSubmittedTimeStamp();
        if (pageSource && sourcePage.texture && (drawn[kTV].width || drawn[kDRC].width))
            pageSource->pageShown(sourcePage.texture, submitted);
        gpu.unlock();
        GX2WaitTimeStamp(submitted);
        takeGPUTimes();
        if (!bootHolds[kTV].on() || !bootHolds[kDRC].on() || bootHolds[kTV].drawsPicture() || bootHolds[kDRC].drawsPicture())
            screensOn(content);
        page.finish();
        overlays[kTV].finish();
        overlays[kDRC].finish();
        return true;
    }
};

// Counts a change for idle frames as the call that made it returns, once its state is in, so a
// frame never takes the count before the change it stands for.
struct ChangeOnReturn {
    Screen::State& state;
    ~ChangeOnReturn() { state.changed(); }
};

ForegroundTarget<Screen::State> Screen::State::foregroundTarget;

Screen::Screen(Layout tv, Layout gamePad)
    : m_state(std::make_unique<State>())
{
    auto& state = *m_state;
    state.layouts[kTV] = tv;
    state.layouts[kDRC] = gamePad;
    state.askedPage[kTV] = tv.page;
    state.askedPage[kDRC] = gamePad.page;
}

Screen::~Screen()
{
    auto& state = *m_state;
    // First, so a callback in progress finishes and none comes after.
    State::foregroundTarget.clear(&state);
    if (!state.started)
        return;
    state.freeKeyboard();
    if (state.shaderLoaded)
        WHBGfxFreeShaderGroup(&state.textureShader);
    if (state.videoShaderLoaded)
        WHBGfxFreeShaderGroup(&state.videoShader);
    if (state.downscaleShaderLoaded)
        WHBGfxFreeShaderGroup(&state.downscaleShader);
    if (state.yuvShaderLoaded)
        WHBGfxFreeShaderGroup(&state.yuvShader);
    if (state.layerShaderLoaded)
        WHBGfxFreeShaderGroup(&state.layerShader);
    if (state.foreground)
        state.give();
    GX2RSetAllocator(nullptr, nullptr);
    GX2Shutdown();
    state.page.free();
    state.overlays[kTV].free();
    state.overlays[kDRC].free();
    release(state.fill.surface.image);
    release(state.tvCopy.surface.image);
    release(state.drcCopy.surface.image);
    release(state.quads);
    for (auto& texture : state.layerTextures)
        if (texture.second.owned)
            release(texture.second.texture.surface.image);
    for (void* image : state.removedImages)
        release(image);
    release(state.whiteTexel.surface.image);
    for (auto& layer : state.layers)
        release(layer.vertices);
    for (auto& layer : state.pageLayers)
        release(layer.vertices);
    for (auto& layer : state.cursorLayers)
        release(layer.vertices);
    release(state.stamps);
    release(state.tvContext);
    release(state.drcContext);
    release(state.commandBuffer);
}

bool Screen::start()
{
    auto& state = *m_state;
    state.commandBuffer = allocate(kCommandBufferSize, GX2_COMMAND_BUFFER_ALIGNMENT);
    if (!state.commandBuffer) {
        state.fail("no room for GX2's command buffer");
        return false;
    }
    uint32_t attributes[] = {
        GX2_INIT_CMD_BUF_BASE, reinterpret_cast<uintptr_t>(state.commandBuffer),
        GX2_INIT_CMD_BUF_POOL_SIZE, kCommandBufferSize,
        GX2_INIT_ARGC, 0,
        GX2_INIT_ARGV, 0,
        GX2_INIT_END,
    };
    GX2Init(attributes);
    state.started = true;
    GX2RSetAllocator(allocateForGX2R, releaseForGX2R);

    // A 1280x720 picture on 720p and 1080p sets, like OSScreen, so the page keeps the size it
    // paints at, in a 1920x1080 buffer on a 1080p set with PRESENT_TV_1080P=1.
    Present::TvScan scan = Present::TvScan::Other;
    GX2TVScanMode scanMode = GX2GetSystemTVScanMode();
    switch (scanMode) {
    case GX2_TV_SCAN_MODE_480I:
    case GX2_TV_SCAN_MODE_480P:
        scan = Present::TvScan::Scan480;
        break;
    case GX2_TV_SCAN_MODE_720P:
        scan = Present::TvScan::Scan720p;
        break;
    case GX2_TV_SCAN_MODE_1080I:
        scan = Present::TvScan::Scan1080i;
        break;
    case GX2_TV_SCAN_MODE_1080P:
        scan = Present::TvScan::Scan1080p;
        break;
    default:
        break;
    }
    const char* big = getenv("PRESENT_TV_1080P");
    Present::TvBuffer tvSize = Present::chooseTvBuffer(scan, GX2GetSystemTVAspectRatio() == GX2_ASPECT_RATIO_16_9, Present::tv1080Asked(big));
    OSReport("Present::Screen: PRESENT_TV_1080P=%s, TV scan mode %d, a %dx%d buffer for the %dx%d picture\n", big ? big : "(unset)",
        static_cast<int>(scanMode), tvSize.width, tvSize.height, tvSize.pictureWidth, tvSize.pictureHeight);
    int tvWidth = tvSize.pictureWidth;
    int tvHeight = tvSize.pictureHeight;
    state.drcMode = GX2GetSystemDRCMode();
    uint32_t unused;
    GX2CalcDRCSize(state.drcMode, GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8, GX2_BUFFERING_MODE_DOUBLE, &state.drcScanSize, &unused);
    state.setTvBuffer(tvSize);
    initColorBuffer(state.drcBuffer, kDRCWidth, kDRCHeight);
    if (!state.acquire())
        return false;
    if (State::foregroundTarget.set(&state)) {
        ProcUIRegisterCallback(PROCUI_CALLBACK_ACQUIRE, State::acquired, nullptr, 100);
        ProcUIRegisterCallback(PROCUI_CALLBACK_RELEASE, State::released, nullptr, 100);
    }

    state.tvContext = state.makeContext(state.tvBuffer);
    state.drcContext = state.makeContext(state.drcBuffer);
    if (!state.tvContext || !state.drcContext) {
        state.fail("no room for the context states");
        return false;
    }
    GX2SetDRCScale(kDRCWidth, kDRCHeight);
    GX2SetSwapInterval(1);

    if (!WHBGfxLoadGFDShaderGroup(&state.textureShader, 0, quad_gsh)) {
        state.fail("the texture shader didn't load");
        return false;
    }
    state.shaderLoaded = true;
    WHBGfxInitShaderAttribute(&state.textureShader, "in_pos", 0, 0, GX2_ATTRIB_FORMAT_FLOAT_32_32);
    WHBGfxInitShaderAttribute(&state.textureShader, "in_texCoord", 0, 8, GX2_ATTRIB_FORMAT_FLOAT_32_32);
    if (!WHBGfxInitFetchShader(&state.textureShader)) {
        state.fail("the texture shader's fetch shader didn't build");
        return false;
    }
    if (WHBGfxLoadGFDShaderGroup(&state.videoShader, 0, nv12_gsh)) {
        state.videoShaderLoaded = true;
        WHBGfxInitShaderAttribute(&state.videoShader, "in_pos", 0, 0, GX2_ATTRIB_FORMAT_FLOAT_32_32);
        WHBGfxInitShaderAttribute(&state.videoShader, "in_texCoord", 0, 8, GX2_ATTRIB_FORMAT_FLOAT_32_32);
        if (!WHBGfxInitFetchShader(&state.videoShader)) {
            state.fail("the video shader's fetch shader didn't build");
            return false;
        }
        GX2UniformVar* range = GX2GetPixelUniformVar(state.videoShader.pixelShader, "range");
        GX2UniformVar* matrix = GX2GetPixelUniformVar(state.videoShader.pixelShader, "matrix");
        if (!range || !matrix) {
            state.fail("the video shader is missing a uniform");
            return false;
        }
        state.videoRange = range->offset;
        state.videoMatrix = matrix->offset;
    } else {
        state.fail("the video shader didn't load");
        return false;
    }
    // Without it, pictures get one tap at every scale.
    if (WHBGfxLoadGFDShaderGroup(&state.downscaleShader, 0, nv12down_gsh)) {
        state.downscaleShaderLoaded = true;
        WHBGfxInitShaderAttribute(&state.downscaleShader, "in_pos", 0, 0, GX2_ATTRIB_FORMAT_FLOAT_32_32);
        WHBGfxInitShaderAttribute(&state.downscaleShader, "in_texCoord", 0, 8, GX2_ATTRIB_FORMAT_FLOAT_32_32);
        auto* luma = GX2GetPixelUniformVar(state.downscaleShader.pixelShader, "lumaTexels");
        auto* chroma = GX2GetPixelUniformVar(state.downscaleShader.pixelShader, "chromaTexels");
        auto* range = GX2GetPixelUniformVar(state.downscaleShader.pixelShader, "range");
        auto* matrix = GX2GetPixelUniformVar(state.downscaleShader.pixelShader, "matrix");
        if (luma && chroma && range && matrix && WHBGfxInitFetchShader(&state.downscaleShader)) {
            state.lumaTexelsRegister = luma->offset;
            state.chromaTexelsRegister = chroma->offset;
            state.downscaleRange = range->offset;
            state.downscaleMatrix = matrix->offset;
        } else {
            OSReport("Present::Screen: the downscale shader has no uniforms or fetch shader, so video gets one tap\n");
            WHBGfxFreeShaderGroup(&state.downscaleShader);
            state.downscaleShaderLoaded = false;
        }
    } else
        OSReport("Present::Screen: the downscale shader didn't load, so video gets one tap\n");
    if (!WHBGfxLoadGFDShaderGroup(&state.yuvShader, 0, yuv420p_gsh)) {
        state.fail("the YUV420P shader didn't load");
        return false;
    }
    state.yuvShaderLoaded = true;
    WHBGfxInitShaderAttribute(&state.yuvShader, "in_pos", 0, 0, GX2_ATTRIB_FORMAT_FLOAT_32_32);
    WHBGfxInitShaderAttribute(&state.yuvShader, "in_texCoord", 0, 8, GX2_ATTRIB_FORMAT_FLOAT_32_32);
    if (!WHBGfxInitFetchShader(&state.yuvShader)) {
        state.fail("the YUV420P shader's fetch shader didn't build");
        return false;
    }
    {
        GX2UniformVar* range = GX2GetPixelUniformVar(state.yuvShader.pixelShader, "range");
        GX2UniformVar* matrix = GX2GetPixelUniformVar(state.yuvShader.pixelShader, "matrix");
        GX2UniformVar* field = GX2GetPixelUniformVar(state.yuvShader.pixelShader, "field");
        GX2UniformVar* rows = GX2GetPixelUniformVar(state.yuvShader.pixelShader, "rows");
        if (!range || !matrix || !field || !rows) {
            state.fail("the YUV420P shader is missing a uniform");
            return false;
        }
        state.yuvRange = range->offset;
        state.yuvMatrix = matrix->offset;
        state.yuvField = field->offset;
        state.yuvRows = rows->offset;
    }
    GX2InitSampler(&state.sampler, GX2_TEX_CLAMP_MODE_CLAMP, GX2_TEX_XY_FILTER_MODE_LINEAR);
    if (!WHBGfxLoadGFDShaderGroup(&state.layerShader, 0, layer_gsh)) {
        state.fail("the layer shader didn't load");
        return false;
    }
    state.layerShaderLoaded = true;
    bool layerAttributes = WHBGfxInitShaderAttribute(&state.layerShader, "in_pos", 0, 0, GX2_ATTRIB_FORMAT_FLOAT_32_32)
        && WHBGfxInitShaderAttribute(&state.layerShader, "in_texCoord", 0, 8, GX2_ATTRIB_FORMAT_FLOAT_32_32)
        && WHBGfxInitShaderAttribute(&state.layerShader, "in_color", 0, 16, GX2_ATTRIB_FORMAT_UNORM_8_8_8_8)
        && WHBGfxInitShaderAttribute(&state.layerShader, "in_black", 0, 20, GX2_ATTRIB_FORMAT_UNORM_8_8_8_8)
        && WHBGfxInitShaderAttribute(&state.layerShader, "in_white", 0, 24, GX2_ATTRIB_FORMAT_UNORM_8_8_8_8)
        && WHBGfxInitShaderAttribute(&state.layerShader, "in_projection", 0, 28, GX2_ATTRIB_FORMAT_FLOAT_32_32_32)
        && WHBGfxInitShaderAttribute(&state.layerShader, "in_second", 0, 40, GX2_ATTRIB_FORMAT_FLOAT_32_32);
    if (!layerAttributes || !WHBGfxInitFetchShader(&state.layerShader)) {
        state.fail("the layer shader's fetch shader didn't build");
        return false;
    }
    for (int wrapU = 0; wrapU < 3; ++wrapU) {
        for (int wrapV = 0; wrapV < 3; ++wrapV) {
            auto& sampler = state.layerSamplers[wrapU][wrapV];
            GX2InitSampler(&sampler, GX2_TEX_CLAMP_MODE_CLAMP, GX2_TEX_XY_FILTER_MODE_LINEAR);
            GX2InitSamplerClamping(&sampler, clampMode(static_cast<LayerWrap>(wrapU)), clampMode(static_cast<LayerWrap>(wrapV)),
                GX2_TEX_CLAMP_MODE_CLAMP);
        }
    }

    state.quads = static_cast<float*>(allocate(kQuads * kQuadBytes, GX2_VERTEX_BUFFER_ALIGNMENT));
    state.screenWidth[kTV] = tvWidth;
    state.screenHeight[kTV] = tvHeight;
    state.screenWidth[kDRC] = kDRCWidth;
    state.screenHeight[kDRC] = kDRCHeight;
    bool planes = state.page.init(tvWidth, tvHeight)
        && (!state.layouts[kTV].overlay || state.overlays[kTV].init(tvWidth, tvHeight))
        && (!state.layouts[kDRC].overlay || state.overlays[kDRC].init(kDRCWidth, kDRCHeight))
        && initTexture(state.fill, 1, 1, kStraightOrder, GX2_SURFACE_USE_TEXTURE)
        && initTexture(state.whiteTexel, 1, 1, kStraightOrder, GX2_SURFACE_USE_TEXTURE);
    if (!state.quads || !planes) {
        state.fail("no room for the page");
        return false;
    }
    *static_cast<uint32_t*>(state.whiteTexel.surface.image) = 0xffffffff;
    invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, state.whiteTexel.surface.image, state.whiteTexel.surface.imageSize);
    state.stamps = static_cast<uint64_t*>(allocate(kStampBytes, 64));
    if (!state.stamps) {
        state.fail("no room for the GPU's timestamps");
        return false;
    }
    memset(state.stamps, 0, kStampBytes);
    DCFlushRange(state.stamps, kStampBytes);
    return true;
}

const char* Screen::error() const
{
    return m_state->error;
}

int Screen::pageWidth() const
{
    return m_state->page.width();
}

int Screen::pageHeight() const
{
    return m_state->page.height();
}

uint32_t* Screen::pagePixels() const
{
    return m_state->page.pixels();
}

int Screen::pageStride() const
{
    return m_state->page.stride();
}

void Screen::lockPage()
{
    m_state->page.lock.lock();
}

void Screen::unlockPage(const std::vector<Rect>& changed, const Rect* video, uint32_t videoColor)
{
    ChangeOnReturn change { *m_state };
    auto& state = *m_state;
    for (auto& rect : changed)
        state.page.changed(rect);
    bool shown = video && video->width > 0 && video->height > 0;
    Rect rect = shown ? *video : Rect { };
    bool moved = shown != state.pendingVideo || rect.x != state.pendingVideoRect.x || rect.y != state.pendingVideoRect.y
        || rect.width != state.pendingVideoRect.width || rect.height != state.pendingVideoRect.height
        || videoColor != state.pendingVideoColor;
    if (moved) {
        state.pendingVideo = shown;
        state.pendingVideoRect = rect;
        state.pendingVideoColor = videoColor;
        state.page.handedOver = true;
    }
    state.page.lock.unlock();
}

void Screen::setPageRect(bool tv, const Rect& rect)
{
    ChangeOnReturn change { *m_state };
    auto& state = *m_state;
    std::lock_guard<std::mutex> locker(state.layoutLock);
    state.askedPage[tv ? kTV : kDRC] = rect;
}

void Screen::setPageAlpha(bool tv, float alpha)
{
    ChangeOnReturn change { *m_state };
    auto& state = *m_state;
    std::lock_guard<std::mutex> locker(state.layoutLock);
    state.askedAlpha[tv ? kTV : kDRC] = std::clamp(alpha, 0.0f, 1.0f);
}

void Screen::setVideoBox(bool tv, const Rect& rect, float zoom)
{
    ChangeOnReturn change { *m_state };
    auto& state = *m_state;
    std::lock_guard<std::mutex> locker(state.layoutLock);
    state.ownBox[tv ? kTV : kDRC] = rect;
    state.ownZoom[tv ? kTV : kDRC] = zoom;
}

Rect Screen::videoBox(bool tv) const
{
    auto& state = *m_state;
    std::lock_guard<std::mutex> locker(state.layoutLock);
    return state.ownBox[tv ? kTV : kDRC];
}

Rect Screen::pageRect(bool tv) const
{
    auto& state = *m_state;
    std::lock_guard<std::mutex> locker(state.layoutLock);
    return state.drawnPage[tv ? kTV : kDRC];
}

TextureId Screen::addTexture(const LayerSurface& from)
{
    ChangeOnReturn change { *m_state };
    if (from.width <= 0 || from.height <= 0 || !from.image)
        return 0;
    GX2Texture texture;
    memset(&texture, 0, sizeof(texture));
    auto& surface = texture.surface;
    surface.dim = GX2_SURFACE_DIM_TEXTURE_2D;
    surface.width = from.width;
    surface.height = from.height;
    surface.depth = 1;
    surface.mipLevels = 1;
    surface.format = from.format;
    surface.aa = GX2_AA_MODE1X;
    surface.use = GX2_SURFACE_USE_TEXTURE;
    surface.tileMode = from.tileMode;
    surface.swizzle = from.swizzle;
    texture.viewNumMips = 1;
    texture.viewNumSlices = 1;
    texture.compMap = from.compMap;
    GX2CalcSurfaceSizeAndAlignment(&surface);
    GX2InitTextureRegs(&texture);
    if (from.imageSize < surface.imageSize)
        return 0;
    surface.image = allocate(surface.imageSize, surface.alignment);
    if (!surface.image)
        return 0;
    memcpy(surface.image, from.image, surface.imageSize);
    DCFlushRange(surface.image, surface.imageSize);
    return m_state->addLayerTexture(texture);
}

TextureId Screen::addTexture(int width, int height, const void* rgba, int stride)
{
    ChangeOnReturn change { *m_state };
    GX2Texture texture;
    if (width <= 0 || height <= 0 || !rgba || !initTexture(texture, width, height, kStraightOrder, GX2_SURFACE_USE_TEXTURE))
        return 0;
    auto* out = static_cast<uint8_t*>(texture.surface.image);
    for (int y = 0; y < height; ++y)
        memcpy(out + y * texture.surface.pitch * 4, static_cast<const uint8_t*>(rgba) + y * stride, width * 4);
    DCFlushRange(texture.surface.image, texture.surface.imageSize);
    return m_state->addLayerTexture(texture);
}

void Screen::removeTexture(TextureId id)
{
    ChangeOnReturn change { *m_state };
    auto& state = *m_state;
    std::lock_guard<std::mutex> locker(state.layerLock);
    auto found = state.layerTextures.find(id);
    if (found == state.layerTextures.end())
        return;
    if (found->second.owned)
        state.removedImages.push_back(found->second.texture.surface.image);
    state.layerTextures.erase(found);
}

TextureId Screen::addTexture(const GX2Texture& texture)
{
    ChangeOnReturn change { *m_state };
    if (!texture.surface.image)
        return 0;
    return m_state->addLayerTexture(texture, false);
}

bool Screen::showBootImage(int tvWidth, int tvHeight, const void* tvRGBA, int gamePadWidth, int gamePadHeight, const void* gamePadRGBA)
{
    auto& state = *m_state;
    if (!state.started || !state.foreground)
        return false;
    OSTime begin = OSGetSystemTime();
    struct Picture {
        int width, height;
        const void* rgba;
    } pictures[2] = { { tvWidth, tvHeight, tvRGBA }, { gamePadWidth, gamePadHeight, gamePadRGBA } };
    bool any = false;
    for (int screen : { kTV, kDRC }) {
        const Picture& picture = pictures[screen];
        if (!picture.rgba || picture.width <= 0 || picture.height <= 0)
            continue;
        TextureId texture = addTexture(picture.width, picture.height, picture.rgba, picture.width * 4);
        if (!texture) {
            OSReport("Present::Screen: no room for the boot picture on the %s\n", screen == kTV ? "TV" : "GamePad");
            continue;
        }
        // The whole screen, top left, top right, bottom right, bottom left.
        LayerQuad quad;
        float right = state.screenWidth[screen];
        float bottom = state.screenHeight[screen];
        const float xs[4] = { 0, right, right, 0 };
        const float ys[4] = { 0, 0, bottom, bottom };
        const float us[4] = { 0, 1, 1, 0 };
        const float vs[4] = { 0, 0, 1, 1 };
        for (int corner = 0; corner < 4; ++corner) {
            quad.corners[corner].x = xs[corner];
            quad.corners[corner].y = ys[corner];
            quad.corners[corner].u = us[corner];
            quad.corners[corner].v = vs[corner];
        }
        quad.texture = texture;
        state.buildLayer(state.bootLayers[screen], screen, { quad });
        state.bootTextures[screen] = state.bootLayers[screen].runs.empty() ? 0 : texture;
        if (!state.bootTextures[screen])
            removeTexture(texture);
        any = any || state.bootTextures[screen];
    }
    if (!any)
        return false;
    state.bootFrame();
    OSReport("Present::Screen: boot picture drawn and the screens on, first draw after start(), %.0f ms in the call, %u draws\n",
        OSTicksToMicroseconds(OSGetSystemTime() - begin) / 1000.0, state.lastFrameDraws);
    return true;
}

void Screen::setCover(std::vector<LayerQuad> tv, std::vector<LayerQuad> gamePad)
{
    ChangeOnReturn change { *m_state };
    auto& state = *m_state;
    std::lock_guard<std::mutex> locker(state.coverLock);
    state.pendingCover[kTV] = std::move(tv);
    state.pendingCover[kDRC] = std::move(gamePad);
    state.coverUp = true;
    state.coverHandedOver = true;
}

void Screen::removeCover()
{
    ChangeOnReturn change { *m_state };
    auto& state = *m_state;
    std::lock_guard<std::mutex> locker(state.coverLock);
    state.coverUp = false;
    state.coverHandedOver = false;
}

void Screen::setInputFilter(std::function<bool(const VPADStatus&)> filter)
{
    auto& state = *m_state;
    std::lock_guard<std::mutex> locker(state.filterLock);
    state.inputFilter = std::move(filter);
}

void Screen::setPass(Pass* pass)
{
    ChangeOnReturn change { *m_state };
    auto& state = *m_state;
    std::lock_guard<std::mutex> locker(state.gpuLock);
    state.pass = pass;
}

void Screen::setLayer(bool tv, std::vector<LayerQuad> quads)
{
    ChangeOnReturn change { *m_state };
    auto& state = *m_state;
    std::lock_guard<std::mutex> locker(state.layerLock);
    auto& layer = state.layers[tv ? kTV : kDRC];
    layer.pending = std::move(quads);
    layer.handedOver = true;
}

void Screen::setCursorQuads(bool tv, std::vector<LayerQuad> quads)
{
    ChangeOnReturn change { *m_state };
    auto& state = *m_state;
    std::lock_guard<std::mutex> locker(state.layerLock);
    auto& layer = state.cursorLayers[tv ? kTV : kDRC];
    layer.pending = std::move(quads);
    layer.handedOver = true;
}

void Screen::setPageQuads(std::vector<LayerQuad> quads, const Rect* box)
{
    ChangeOnReturn change { *m_state };
    auto& state = *m_state;
    state.pendingPageQuads = std::move(quads);
    state.pageQuadsHandedOver = true;
    state.pendingPageBox = box;
    state.pendingPageBoxRect = box ? *box : Rect { };
    state.page.handedOver = true;
}

void Screen::setLayerBox(const Rect* box)
{
    ChangeOnReturn change { *m_state };
    auto& state = *m_state;
    std::lock_guard<std::mutex> locker(state.layerLock);
    state.pendingLayerBox = box;
    state.pendingLayerBoxRect = box ? *box : Rect { };
    state.layerBoxHandedOver = true;
}

void Screen::traceSync(bool on)
{
    auto& state = *m_state;
    std::lock_guard<std::mutex> gpu(state.gpuLock);
    state.syncTrace = on;
}

std::string Screen::takeSyncLine()
{
    auto& state = *m_state;
    SyncWindow window;
    {
        std::lock_guard<std::mutex> gpu(state.gpuLock);
        window = state.syncWindow;
        state.syncWindow = { };
    }
    return syncLine(window);
}

uint32_t* Screen::overlayPixels(bool tv) const
{
    return m_state->overlays[tv ? kTV : kDRC].pixels();
}

int Screen::overlayStride(bool tv) const
{
    return m_state->overlays[tv ? kTV : kDRC].stride();
}

void Screen::lockOverlay(bool tv)
{
    m_state->overlays[tv ? kTV : kDRC].lock.lock();
}

void Screen::unlockOverlay(bool tv, const Rect& changed)
{
    ChangeOnReturn change { *m_state };
    auto& overlay = m_state->overlays[tv ? kTV : kDRC];
    overlay.changed(changed);
    overlay.lock.unlock();
}

bool Screen::frame()
{
    return m_state->frame();
}

void Screen::setIdleFrames(bool on)
{
    m_state->idleOn.store(on, std::memory_order_relaxed);
    m_state->changed();
}

void Screen::setVideoSource(VideoSource* source)
{
    ChangeOnReturn change { *m_state };
    m_state->videoSource = source;
}

void Screen::setVideoDownscale(bool on)
{
    ChangeOnReturn change { *m_state };
    m_state->downscale = on;
    m_state->downscaleDecided = true;
    m_state->loggedPicture[kTV][0] = m_state->loggedPicture[kDRC][0] = 0;
}

bool Screen::videoDownscale() const
{
    return m_state->downscale && m_state->downscaleShaderLoaded;
}

void Screen::setPageSource(PageSource* source)
{
    ChangeOnReturn change { *m_state };
    auto& state = *m_state;
    state.pageSource = source;
    state.sourcePage = { };
}

void Screen::showKeyboard(const std::string& text, const std::string& hint, int maxLength, bool password, bool tv)
{
    ChangeOnReturn change { *m_state };
    showKeyboard(text, hint, maxLength, password, tv, { });
}

void Screen::showKeyboard(const std::string& text, const std::string& hint, int maxLength, bool password, bool tv, const KeyboardLook& look)
{
    ChangeOnReturn change { *m_state };
    auto& state = *m_state;
    std::lock_guard<std::mutex> locker(state.keyboardLock);
    // Read at the first ask, for every ask after it.
    if (!std::exchange(state.keyboardSanitizeDecided, true)) {
        const char* value = getenv("KEYBOARD_SANITIZE");
        bool on = keyboardSwitchOn(value);
        state.keyboardFlow.setSanitize(on);
        OSReport("Present::Screen: KEYBOARD_SANITIZE=%s, text for the keyboard is %s\n", value ? value : "(unset)",
            on ? "cleaned of control characters first" : "handed over as it is");
    }
    if (look.keysTop > 0 && !std::exchange(state.keyboardSplitDecided, true)) {
        const char* value = getenv("KEYBOARD_SPLIT");
        bool on = keyboardSwitchOn(value);
        state.keyboardFlow.setSplit(on);
        OSReport("Present::Screen: KEYBOARD_SPLIT=%s, touches above the keys alone go to %s\n", value ? value : "(unset)",
            on ? "the app" : "the keyboard");
    }
    state.keyboardFlow.ask({ text, hint, maxLength, password, tv, look.ok, look.selectText, look.copyPaste, look.predict, look.live, look.keysOnly,
        look.keysTop, look.reservedButtons });
}

bool Screen::reopenKeyboard(const std::string& text, const std::string& hint, int maxLength, bool password, bool tv, const char* why)
{
    ChangeOnReturn change { *m_state };
    auto& state = *m_state;
    std::lock_guard<std::mutex> locker(state.keyboardLock);
    auto result = state.keyboardFlow.askAgain({ text, hint, maxLength, password, tv });
    switch (result) {
    case KeyboardFlow::Reopen::Asked:
        OSReport("Present::Screen: keyboard reopen: %s on a field that kept focus\n", why);
        return true;
    case KeyboardFlow::Reopen::Up:
        OSReport("Present::Screen: keyboard reopen: %s, a keyboard is already up, nothing new\n", why);
        return false;
    case KeyboardFlow::Reopen::Answer:
        OSReport("Present::Screen: keyboard reopen: %s, the last answer isn't taken yet, nothing new\n", why);
        return false;
    }
    return false;
}

void Screen::hideKeyboard(const char* why)
{
    ChangeOnReturn change { *m_state };
    auto& state = *m_state;
    std::lock_guard<std::mutex> locker(state.keyboardLock);
    state.keyboardFlow.dismiss(why);
}

bool Screen::keyboardShown()
{
    auto& state = *m_state;
    std::lock_guard<std::mutex> locker(state.keyboardLock);
    return state.keyboardFlow.busy();
}

bool Screen::keyboardInput(const VPADStatus& sample)
{
    auto& state = *m_state;
    {
        std::lock_guard<std::mutex> locker(state.filterLock);
        if (state.inputFilter && state.inputFilter(sample))
            return true;
    }
    std::lock_guard<std::mutex> locker(state.keyboardLock);
    // Presses from a sample the frames haven't run yet carry over into this one.
    bool fresh = state.keyboardFlow.fresh();
    uint32_t trigger = fresh ? state.keyboardSample.trigger : 0;
    uint32_t release = fresh ? state.keyboardSample.release : 0;
    VPADTouchData point;
    VPADTouchData raw = sample.tpNormal;
    VPADGetTPCalibratedPointEx(VPAD_CHAN_0, VPAD_TP_854X480, &point, &raw);
    // The point is unsigned in VPAD's struct, and goes past the edges as a negative number.
    int x = point.x > 0x7fff ? static_cast<int>(point.x) - 0x10000 : point.x;
    int y = point.y > 0x7fff ? static_cast<int>(point.y) - 0x10000 : point.y;
    auto owner = state.keyboardFlow.fed(sample.tpNormal.touched, x, y, sample.hold | sample.trigger | sample.release,
        OSTicksToMilliseconds(OSGetSystemTime()));
    state.keyboardSample = sample;
    state.keyboardSample.trigger |= trigger;
    state.keyboardSample.release |= release;
    // A touch of the app's reaches the keyboard as a sample with no finger, so it still runs every
    // frame and isn't starved.
    if (state.keyboardFlow.split().owner() == TouchSplit::Owner::App)
        state.keyboardSample.tpNormal.touched = 0;
    state.keyboardSample.hold = state.keyboardFlow.keyboardButtons(state.keyboardSample.hold);
    state.keyboardSample.trigger = state.keyboardFlow.keyboardButtons(state.keyboardSample.trigger);
    state.keyboardSample.release = state.keyboardFlow.keyboardButtons(state.keyboardSample.release);
    return owner == KeyboardFlow::Owner::Keyboard;
}

Screen::KeyboardAnswer Screen::keyboardAnswer(std::string& text)
{
    auto& state = *m_state;
    std::lock_guard<std::mutex> locker(state.keyboardLock);
    switch (state.keyboardFlow.answer(text)) {
    case KeyboardFlow::Answer::Ok:
        return KeyboardAnswer::Ok;
    case KeyboardFlow::Answer::Cancel:
        return KeyboardAnswer::Cancel;
    case KeyboardFlow::Answer::None:
        break;
    }
    return KeyboardAnswer::None;
}

bool Screen::keyboardTyped(std::string& text)
{
    auto& state = *m_state;
    std::lock_guard<std::mutex> locker(state.keyboardLock);
    return state.keyboardFlow.typed(text);
}

void Screen::keyboardPaste(const std::string& text)
{
    ChangeOnReturn change { *m_state };
    auto& state = *m_state;
    std::lock_guard<std::mutex> locker(state.keyboardLock);
    state.keyboardFlow.paste(text);
}

void Screen::keyboardSelectAll()
{
    ChangeOnReturn change { *m_state };
    auto& state = *m_state;
    std::lock_guard<std::mutex> locker(state.keyboardLock);
    state.keyboardFlow.selectAll();
}

bool Screen::keyboardKeysUp(bool& selected)
{
    auto& state = *m_state;
    std::lock_guard<std::mutex> locker(state.keyboardLock);
    selected = state.keyboardFlow.keysSelected();
    return state.keyboardFlow.keysUp();
}

void Screen::setKeyboardOwnReads(bool ownReads)
{
    auto& state = *m_state;
    std::lock_guard<std::mutex> locker(state.keyboardLock);
    state.keyboardFlow.setOwnReads(ownReads);
}

void Screen::prepareKeyboard()
{
    m_state->keyboardPrepare = true;
}

void Screen::setKeyboardRemotes(std::function<bool(int, KPADStatus&)> from)
{
    m_state->keyboardRemotes.set(std::move(from));
}

void Screen::setKeyboardLog(std::function<void(const std::string&)> log)
{
    auto& state = *m_state;
    std::lock_guard<std::mutex> locker(state.keyboardLock);
    state.keyboardLog = std::move(log);
}

void Screen::setKeyboardTrace(std::function<void(const std::string&)> trace)
{
    auto& state = *m_state;
    std::lock_guard<std::mutex> locker(state.keyboardLock);
    state.keyboardTrace = std::move(trace);
}

bool Screen::readBack(bool tv, std::vector<uint32_t>& pixels, int& width)
{
    auto& state = *m_state;
    if (!state.started || !state.foreground)
        return false;
    auto& buffer = tv ? state.tvBuffer : state.drcBuffer;
    auto& copy = tv ? state.tvCopy : state.drcCopy;
    int height = buffer.surface.height;
    width = buffer.surface.width;
    // The TV's buffer gets smaller when a 1920x1080 one stops fitting.
    if (copy.surface.image && (static_cast<int>(copy.surface.width) != width || static_cast<int>(copy.surface.height) != height)) {
        release(copy.surface.image);
        copy.surface.image = nullptr;
    }
    if (!copy.surface.image && !initTexture(copy, width, height, kStraightOrder, GX2_SURFACE_USE_TEXTURE | GX2_SURFACE_USE_COLOR_BUFFER))
        return false;
    {
        std::lock_guard<std::mutex> gpu(state.gpuLock);
        state.gpuHolder = &state;
        GX2SetContextState(tv ? state.tvContext : state.drcContext);
        GX2CopySurface(&buffer.surface, 0, 0, &copy.surface, 0, 0);
        // The copy draws, so its pixels leave the color cache and the context state goes in again.
        invalidate(GX2_INVALIDATE_MODE_COLOR_BUFFER, copy.surface.image, copy.surface.imageSize);
        GX2SetContextState(tv ? state.tvContext : state.drcContext);
        GX2DrawDone();
    }
    DCInvalidateRange(copy.surface.image, copy.surface.imageSize);
    pixels.resize(width * height);
    for (int y = 0; y < height; ++y)
        memcpy(pixels.data() + y * width, static_cast<uint8_t*>(copy.surface.image) + y * copy.surface.pitch * 4, width * 4);
    return true;
}

uint32_t Screen::videoFrames(bool tv) const
{
    return m_state->videoFrames[tv ? kTV : kDRC].load(std::memory_order_relaxed);
}

Screen::GPUTimes Screen::gpuTimes() const
{
    return m_state->gpuTimes;
}

Screen::FrameCounts Screen::takeFrameCounts()
{
    auto& state = *m_state;
    std::lock_guard<std::mutex> gpu(state.gpuLock);
    FrameCounts window = state.countWindow;
    state.countWindow = { };
    return window;
}

Screen::CountLines Screen::takeCountLines()
{
    FrameCounts window = takeFrameCounts();
    CountLines lines;
    if (!window.frames && !window.skipped)
        return lines;
    char text[320];
    unsigned frames = window.frames ? window.frames : 1;
    int length = snprintf(text, sizeof(text), "%u frames, %.1f draws a frame on average and %u at most, %.2f ms sending them on average and "
        "%.2f at most, %u context states in a frame at most", window.frames, static_cast<double>(window.draws) / frames,
        window.mostDraws, window.drawMs / frames, window.mostDrawMs, window.mostContextStates);
    if (window.skipped && length > 0 && static_cast<size_t>(length) < sizeof(text))
        snprintf(text + length, sizeof(text) - length, ", %u let go with nothing new", window.skipped);
    lines.counts = text;
    if (window.overBudget) {
        double over = window.overBudget;
        snprintf(text, sizeof(text),
            "warning: %u of %u frames went past %u draws or %.0f ms sending them; those took %.2f ms on average, %.2f of it waiting "
            "on locks and %.2f drawing the keyboard, and %u of them lost the core while sending",
            window.overBudget, window.frames, kDrawBudget, kDrawBudgetMs, window.overMs / over, window.overLockMs / over,
            window.overKeyboardMs / over, window.overOffCore);
        lines.warning = text;
    }
    return lines;
}

bool Screen::lockGPU(const void* holder)
{
    auto& state = *m_state;
    state.gpuLock.lock();
    bool changed = state.gpuHolder != holder;
    state.gpuHolder = holder;
    if (changed)
        ++state.frameContextStates;
    return changed;
}

void Screen::unlockGPU()
{
    ChangeOnReturn change { *m_state };
    m_state->gpuLock.unlock();
}

bool Screen::gpuAvailable() const
{
    return m_state->started && m_state->foreground && !m_state->releasePending;
}

} // namespace Present
