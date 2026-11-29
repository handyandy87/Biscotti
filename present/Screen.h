// The TV and the GamePad through GX2, for an app built on the engine. Each screen has a layout:
// where the page goes on it, scaled to fit and centered, and whether the app draws an image of its
// own over it. A frame fills the box the page leaves for video and puts the video in it, draws the
// page over that by the page's own alpha, then the app's quads that go with the page, the app's
// layer of textured quads, the app's image, the Wii Remote cursors, and the system keyboard over
// everything. Frames go out at vsync.
//
// The page lives in two places: the buffer the app paints into, and a texture the GPU samples.
// Only the rects that changed get copied from one to the other, on the GPU, at the start of a
// frame. So the GPU never samples a page halfway through a paint, and a slow paint holds up the
// page but never the frames. Sampling swaps Cairo's byte order around, so nothing gets converted
// on the CPU. The app's images go the same way.
//
// Unless a function says otherwise, everything runs on the thread that runs ProcUI's loop, since
// ProcUI calls back on it to give up the display for the HOME menu and to take it back, and GX2
// belongs to that thread's core.
//
// Provisional.

#pragma once

#include <coreinit/time.h>
#include <cstdint>
#include <functional>
#include <gx2/enum.h>
#include <gx2/texture.h>
#include <gx2/utils.h>
#include <memory>
#include <string>
#include <vector>
#include <padscore/kpad.h>
#include <vpad/input.h>

#include "Yuv.h"

namespace Present {

struct Rect {
    int x { 0 };
    int y { 0 };
    int width { 0 };
    int height { 0 };
};

// How a decoded picture's planes are laid out.
enum class PictureFormat {
    // Luma as R8 and chroma as R8G8 at half size, the way the console's H.264 decoder writes them.
    Nv12,
    // Luma, Cb and Cr each as R8, the two chroma planes at half size, the way a software decoder
    // puts them out. chroma is Cb and cr is Cr.
    Yuv420p,
};

// A decoded picture. width and height are the picture's, which can be less than its textures'
// (1080 rows of a 1088-row texture). An interlaced picture holds two fields woven together. Every
// picture goes through matrix and fullRange, BT.709 limited range unless its source says. A
// Yuv420p picture that's interlaced has each field go out on a frame of its own, which needs each
// new picture in a different luma texture from the one before. Nv12 pictures are drawn whole.
struct VideoFrame {
    const GX2Texture* luma { nullptr };
    const GX2Texture* chroma { nullptr };
    const GX2Texture* cr { nullptr };
    PictureFormat format { PictureFormat::Nv12 };
    int width { 0 };
    int height { 0 };
    bool interlaced { false };
    bool topFieldFirst { false };
    ColorMatrix matrix { ColorMatrix::Bt709 };
    bool fullRange { false };
};

// Where the video box's pictures come from.
class VideoSource {
public:
    virtual ~VideoSource() = default;
    // Once a frame, on the screen's thread, before it draws: the picture to show now. False for
    // none yet, which leaves the box its color. The picture has to stay as it is until the next
    // call.
    virtual bool videoFrame(VideoFrame&) = 0;
};

// The page drawn on the GPU in place of the painted one: a texture the page's size, RGBA and
// premultiplied, and the box the page leaves for video, in its pixels, and the 0xRRGGBB that fills
// it until there's video, the way unlockPage() hands them over.
struct PageFrame {
    const GX2Texture* texture { nullptr };
    bool video { false };
    Rect videoRect;
    uint32_t videoColor { 0 };
};

// Where the page comes from when something draws it on the GPU, a View that composites.
class PageSource {
public:
    virtual ~PageSource() = default;
    // Once a frame, on the screen's thread, holding the GPU lock: the page to draw. False keeps the
    // one the screen had. The texture has to stay as it is until pageShown() says the GPU is done
    // with it.
    virtual bool pageFrame(PageFrame&) = 0;
    // Once a frame the page was drawn from texture, on the screen's thread, still holding the GPU
    // lock, so nothing can have drawn into it since: the GX2 timestamp the GPU is done with the
    // frame at.
    virtual void pageShown(const GX2Texture*, OSTime done) = 0;
};

// The app's layer: textured quads the frames draw over the page and under the app's image, the way
// the console's own apps draw their layouts. The app hands over each screen's quads whole and the
// frames keep drawing them until it hands over others, so a frame costs draws and nothing on the
// CPU, however much the layer holds.
using TextureId = uint32_t;

// A texture for the layer as a BFLIM file holds one: the bytes already laid out for the GPU, tiled
// and swizzled the way the fields say. One mip level.
struct LayerSurface {
    GX2SurfaceFormat format { GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8 };
    GX2TileMode tileMode { GX2_TILE_MODE_LINEAR_ALIGNED };
    // As GX2Surface holds it: a BFLIM's three swizzle bits, the top of its tile mode byte, go in at
    // bit 8.
    uint32_t swizzle { 0 };
    int width { 0 };
    int height { 0 };
    // Which of a texel's channels the shader gets as red, green, blue and alpha (GX2_COMP_MAP).
    uint32_t compMap { GX2_COMP_MAP(GX2_SQ_SEL_R, GX2_SQ_SEL_G, GX2_SQ_SEL_B, GX2_SQ_SEL_A) };
    // The bytes, at least as many as GX2 works out for the surface.
    const void* image { nullptr };
    uint32_t imageSize { 0 };
};

enum class LayerBlend : uint8_t {
    // Straight alpha over what's there.
    Over,
    // Its color times its alpha added to what's there.
    Add,
    // What's there times its color.
    Multiply,
    // Its color, already times its alpha, over what's there.
    Premultiplied,
    // Its color and alpha in place of what's there.
    Replace,
};

enum class LayerWrap : uint8_t {
    Clamp,
    Repeat,
    Mirror,
};

// When a quad's texel stays, going by its alpha against alphaRef. Always keeps everything.
enum class LayerAlphaTest : uint8_t {
    Always,
    Never,
    Less,
    LessOrEqual,
    Equal,
    NotEqual,
    GreaterOrEqual,
    Greater,
};

struct LayerCorner {
    // In the screen's pixels.
    float x { 0 };
    float y { 0 };
    float u { 0 };
    float v { 0 };
    // 0xRRGGBBAA, which the texel gets multiplied by.
    uint32_t color { 0xffffffff };
    // Where the projected texture gets read with secondCoords.
    float u2 { 0 };
    float v2 { 0 };
};

// How a quad's second texture goes on its texel, a channel at a time: times it, added up to white,
// taken away down to black, in place of it, or left out.
enum class LayerCombine : uint8_t {
    Modulate,
    Add,
    Subtract,
    Replace,
    Keep,
};

// One quad of the layer. Its color is the texel run from black to white, channel by channel and
// alpha too, times the corner's color: black + (white - black) * texel, then * color. It's straight
// alpha, and the blend takes it from there. A quad with a projected texture takes the texel's color
// from that one, read at the pixel's place on the screen (u left to right, v bottom to top), moved
// by warp's red and green less a half times warpScale, with warp read at the corner's u, v. Its
// alpha is the two alphas multiplied. With projectedAdd the projected color goes on the texel's
// color, up to white, in place of standing in for it. With projectedTile it multiplies the texel.
// With secondCoords the projected texture is a plain second map read at the corners' u2, v2 and
// combined with the texel by secondColor and secondAlpha.
struct LayerQuad {
    // Top left, top right, bottom right, bottom left.
    LayerCorner corners[4];
    uint32_t black { 0x00000000 };
    uint32_t white { 0xffffffff };
    // 0 for none, which reads as a white texel.
    TextureId texture { 0 };
    LayerWrap wrapU { LayerWrap::Clamp };
    LayerWrap wrapV { LayerWrap::Clamp };
    LayerBlend blend { LayerBlend::Over };
    LayerAlphaTest alphaTest { LayerAlphaTest::Always };
    float alphaRef { 0 };
    // 0 for none. A projected texture with no warp reads where it is.
    TextureId projected { 0 };
    LayerWrap projectedWrapU { LayerWrap::Clamp };
    LayerWrap projectedWrapV { LayerWrap::Clamp };
    TextureId warp { 0 };
    float warpScaleU { 0 };
    float warpScaleV { 0 };
    bool projectedAdd { false };
    // More than 0 makes the projected texture a pattern: it multiplies the texel's color and alpha,
    // read repeating at one texel to the screen's pixel, centered on the screen, v down. The
    // texture is this many pixels across.
    float projectedTile { 0 };
    // A pattern's reading place turned, scaled and moved around the middle of the texture that sits
    // at the screen's center: from there, u' = a u + b v + c and v' = d u + e v + f, in textures.
    float projectedMatrix[6] { 1, 0, 0, 0, 1, 0 };
    bool secondCoords { false };
    LayerCombine secondColor { LayerCombine::Modulate };
    LayerCombine secondAlpha { LayerCombine::Modulate };
};

// A page rect that means the screen's own rect, so the page goes over the whole screen, whatever
// size the TV turns out to be.
constexpr Rect kWholeScreen { 0, 0, 1 << 16, 1 << 16 };

// What one screen shows. page is where the page goes, in the screen's pixels: the page gets scaled
// to fit inside it and centered there, with the video box moved and scaled along with it, and an
// empty rect leaves the page off. With overlay, the app draws an image the size of the screen,
// which goes over the page and the video.
struct Layout {
    Rect page;
    bool overlay { false };
};

// GX2Invalidate over the 256-byte blocks that hold size bytes from start. The GPU takes the base in
// 256-byte units, so a start inside a block would leave up to 255 bytes at the end out.
void invalidate(GX2InvalidateMode, const void* start, uint32_t size);
// What invalidate() hands GX2Invalidate: the first block's address and the bytes to the end of the
// last.
struct Blocks {
    uintptr_t base { 0 };
    uint32_t size { 0 };
};
Blocks invalidateBlocks(const void* start, uint32_t size);

class Screen {
public:
    Screen(Layout tv, Layout gamePad);
    ~Screen();

    Screen(const Screen&) = delete;
    Screen& operator=(const Screen&) = delete;

    // Sets up GX2, both screens and their buffers, and takes ProcUI's foreground callbacks. Returns
    // false with the reason in error() when any of that fails.
    bool start();
    const char* error() const;

    // The page's size, the TV picture's: 1280x720 on 720p and 1080p sets, where the scaler takes it
    // the rest of the way the way it does for OSScreen, and 854x480 or 640x480 on 480p ones. With
    // PRESENT_TV_1080P=1 a 1080p set's buffer is 1920x1080 and the picture stays 1280x720.
    int pageWidth() const;
    int pageHeight() const;

    // Where the page gets painted: premultiplied 32-bit ARGB in the CPU's byte order, Cairo's,
    // stride bytes a row. Any thread may paint it, holding lockPage() meanwhile, and then hands
    // over with unlockPage() the rects it changed, the box the page leaves for video (or nullptr
    // for none), and the 0xRRGGBB that fills that box until there's video to show.
    uint32_t* pagePixels() const;
    int pageStride() const;
    void lockPage();
    void unlockPage(const std::vector<Rect>& changed, const Rect* video, uint32_t videoColor);

    // Moves the page on a screen, from any thread, from the next frame on. A rect can run past the
    // screen's edges, and that part doesn't show. An empty rect takes the page off that screen.
    void setPageRect(bool tv, const Rect&);
    // Where the page went on a screen in the last frame, after fitting, in that screen's pixels, so
    // a touch on the GamePad can be taken back to the page. Empty while it's off. Any thread.
    Rect pageRect(bool tv) const;
    // How much of the page shows on a screen, 0 to 1, from the next frame on, video box and all
    // under it as they are. 1 until set, and at 1 the page draws as it always has. The page's
    // composited layers keep their own alpha. Any thread.
    void setPageAlpha(bool tv, float alpha);

    // Pictures for the video box: fitted inside it and centered, with the box's color around them.
    // nullptr for none. On the screen's thread, between frames.
    void setVideoSource(VideoSource*);
    // Whether a picture drawn more than kDownscaleFrom times smaller than it is gets averaged over
    // each screen pixel's footprint instead of read with one bilinear tap. On unless env.txt sets
    // VIDEO_DOWNSCALE=0, which gets read when the first picture is drawn. For test apps, on the
    // screen's thread, between frames.
    static constexpr float kDownscaleFrom = 1.2f;
    void setVideoDownscale(bool);
    bool videoDownscale() const;

    // A screen's own video box, in its pixels, in place of the page there, whatever box the page
    // has: the picture as big as fits with its shape kept, or stretched to the box when its shape is
    // within kVideoBoxSnap of the box's, then zoom times that around the box's middle, cut at the
    // box, with black around it. The layer and the overlay still go over it. An empty rect gives the
    // screen back its page. Any thread, from the next frame on.
    static constexpr float kVideoBoxSnap = 0.05f;
    void setVideoBox(bool tv, const Rect&, float zoom = 1);
    Rect videoBox(bool tv) const;
    // Goes up with each frame that draws a picture on a screen, in the page's video box or its own.
    // Any thread.
    uint32_t videoFrames(bool tv) const;

    // The page from source in place of the painted one, from the next frame on, with its video box
    // too. nullptr goes back to the painted page and its box. On the screen's thread, between
    // frames.
    void setPageSource(PageSource*);

    // Textures for the layer, from any thread once the screen has started. The bytes get copied, so
    // the caller's can go right away. The first takes a BFLIM's surface as it is, the second
    // straight-alpha RGBA, R,G,B,A in memory, stride bytes a row. Each returns the texture's id, or 0
    // with too few bytes or no room for them.
    TextureId addTexture(const LayerSurface&);
    TextureId addTexture(int width, int height, const void* rgba, int stride);
    // A texture whose memory stays the caller's, like the color buffer a Pass draws into: the layer
    // samples it as it is, and removeTexture() only takes the id away. Any thread once the screen
    // has started; the memory has to stay until the id is gone and a frame has passed.
    TextureId addTexture(const GX2Texture&);
    // From any thread. Quads that still name the texture get left out from then on, and its
    // memory goes once no frame can still read it.
    void removeTexture(TextureId);
    // A screen's layer, from any thread: the quads in that screen's pixels (the TV's are
    // pageWidth() by pageHeight(), the GamePad's 854x480), drawn in their order from the next
    // frame on until another list replaces them. An empty list takes the layer off. Quads in a row
    // that share a texture, wrapping, blend and alpha test go to the GPU as one draw.
    void setLayer(bool tv, std::vector<LayerQuad> quads);
    // Quads that belong to the painted page, in its pixels, the way the video box is: on each screen
    // that shows the page they go over it and under the layer, scaled and moved along with it. From
    // the thread that paints, holding lockPage(), and the frame that takes that page takes them, so
    // they never show over another page. They stay until another list replaces them, and an empty
    // list takes them off. A page from a source goes without them. box is the video box they were
    // laid out around, for the sync trace, or nullptr.
    void setPageQuads(std::vector<LayerQuad> quads, const Rect* box);
    // For the sync trace, when the app lays quads out around the video box in its layer instead: the
    // box, or nullptr for none, taken with the next layer a frame takes. Any thread.
    void setLayerBox(const Rect* box);
    // The Wii Remote cursors on a screen, as setLayer, but drawn over the app's image.
    void setCursorQuads(bool tv, std::vector<LayerQuad> quads);

    // A cover over everything on both screens, for a screensaver: while one is up, a frame clears
    // each screen to black and draws that screen's quads (in its pixels, as the layer's are) and
    // nothing else, and a frame after one that drew the cover as it is now sends the GPU nothing at
    // all, so the screens keep their picture. The page goes on being painted and handed over, and
    // the first frame after the cover comes off copies everything that changed meanwhile. Any
    // thread, from the next frame on.
    void setCover(std::vector<LayerQuad> tv, std::vector<LayerQuad> gamePad);
    void removeCover();

    // The app's boot picture for each screen (straight-alpha RGBA, R,G,B,A in memory, width * 4 bytes
    // a row, a null pointer for none), drawn at once as a frame of its own with both screens turned
    // on, and drawn under every frame after it until a frame has something on the screen past the
    // clear. A screen with no picture waits for its first content as it did. Once, right after
    // start(), on the thread that draws. Returns whether any screen shows its picture; the first
    // draw's time goes to the log.
    bool showBootImage(int tvWidth, int tvHeight, const void* tvRGBA, int gamePadWidth, int gamePadHeight, const void* gamePadRGBA);

    // Sees every GamePad sample before the keyboard does, on the thread that reads the GamePad, and
    // true takes the sample from the keyboard and the app. Any thread; an empty one takes it off.
    void setInputFilter(std::function<bool(const VPADStatus&)>);

    // An app's own drawing on the GPU, into textures of its own that its layer quads sample. Each
    // frame calls draw() before either screen draws, on the frames' thread with the GPU held. It
    // sets its own context state first, leaves its textures invalidated for sampling, and returns
    // how many draws it sent, which go in the frame's counts.
    class Pass {
    public:
        virtual ~Pass() = default;
        virtual unsigned draw() = 0;
    };
    // The pass frames call from the next one on, nullptr for none. Any thread but the frames'.
    // Once it returns, no frame calls the one before.
    void setPass(Pass*);

    // The sync trace, off until turned on: the frames that drew the video box, and of those the
    // frames the painted page's see-through hole and the box the picture fills were more than a
    // pixel apart, and the frames the box the page quads or the layer were laid out around and the
    // box the frame drew were, each with the most pixels and the most frames in a row. The hole gets
    // found each time a frame takes a painted page, along the box's middle row and column from its
    // middle out, and a page from a source goes unchecked. takeSyncLine() hands back what the
    // frames since the last call counted as a line for the log, empty when none drew the box. Any
    // thread.
    void traceSync(bool on);
    std::string takeSyncLine();

    // The app's image over a screen whose layout has overlay: the size of the screen (the TV's is
    // the page's size, the GamePad's 854x480), in the page's format, locked the same way.
    uint32_t* overlayPixels(bool tv) const;
    int overlayStride(bool tv) const;
    void lockOverlay(bool tv);
    void unlockOverlay(bool tv, const Rect& changed);

    // One frame on both screens: waits for the last one to go up, copies what changed, draws,
    // swaps and waits for the GPU to finish. Does nothing while the HOME menu has the display, and
    // after a return from it that couldn't take the display's buffers back, tries for them again
    // once a second, with the reason in error() meanwhile.
    // With idle frames on, a frame with nothing new only waits for the next vsync. True when it
    // drew.
    bool frame();
    // Off until turned on: a frame where nothing was handed over or set since the last one, and
    // nothing on screen moves by itself (a video, the keyboard, a pass, a page source), isn't drawn,
    // and the screens keep showing the last one; a still screen still draws once a second
    // (IdleFrames.h). The count line says how many went. Any thread.
    void setIdleFrames(bool on);

    // The system keyboard, over everything on the GamePad, and on the TV too with tv. Any thread
    // may ask for it, and the frames bring it up. text is what the field holds and hint what it
    // shows while empty, both UTF-8; maxLength is in characters, -1 for none. The keyboard gets
    // made the first time it's asked for, and keeps its memory from then on.
    void showKeyboard(const std::string& text, const std::string& hint, int maxLength, bool password, bool tv);
    // The same with the OK button's label, empty for the keyboard's own, the text it opens with
    // selected, Copy and Paste buttons, the word prediction row (never for a password), the
    // text handed out by keyboardTyped as it's typed, and only the keys at the bottom of the
    // GamePad with the app's own picture above them, the input form when swkbd won't. With the
    // keys alone showing, a touch that starts above keysTop (GamePad pixels, 854x480; 0 for none)
    // is the app's until the finger lifts: keyboardInput returns false for it and swkbd gets the
    // sample with no finger on it. reservedButtons, VPADStatus::hold's bits, go to the app and
    // never to swkbd, except B, which stays swkbd's backspace. KEYBOARD_SPLIT=0 turns keysTop off.
    struct KeyboardLook {
        std::string ok;
        bool selectText { false };
        bool copyPaste { false };
        bool predict { false };
        bool live { false };
        bool keysOnly { false };
        int keysTop { 0 };
        uint32_t reservedButtons { 0 };
    };
    void showKeyboard(const std::string& text, const std::string& hint, int maxLength, bool password, bool tv, const KeyboardLook&);
    // The keyboard again for a tap or A on a field that kept focus after its keyboard closed. It does
    // nothing, and returns false, while a keyboard is up or coming up or an answer is waiting to be
    // taken, so a second tap can't take it down. The log says which. why names the input.
    bool reopenKeyboard(const std::string& text, const std::string& hint, int maxLength, bool password, bool tv, const char* why);
    // Takes the keyboard down with no answer for what asked for it. why goes in the log.
    void hideKeyboard(const char* why = "app");
    // Whether the keyboard is up or on its way up or down. It has the GamePad's input meanwhile.
    bool keyboardShown();
    // From the thread that reads the GamePad, with every sample it reads. True when the keyboard
    // takes the sample, which the app then leaves alone. False for a touch above the keys' edge and
    // a reserved button, KeyboardLook, which the app gets as they are.
    bool keyboardInput(const VPADStatus&);
    // What the keyboard came back with: Ok and the text in UTF-8, or Cancel. Every ask gets one
    // answer unless hideKeyboard or a newer ask comes first. Each is handed out once; None while
    // there's no new one.
    enum class KeyboardAnswer {
        None,
        Ok,
        Cancel,
    };
    KeyboardAnswer keyboardAnswer(std::string& text);
    // For a live ask, the text in UTF-8 each time it changes while the keyboard is up, read about
    // every 100 ms. True once per change; never after that ask's answer.
    bool keyboardTyped(std::string& text);
    // Whether the keys alone are showing, as of the last frame, with selected set while all their
    // text is selected.
    bool keyboardKeysUp(bool& selected);
    // On the keys alone, from the next frame: UTF-8 text in at the end of what's typed, or in place
    // of it while it's all selected, and all of it selected. Dropped while they aren't up.
    void keyboardPaste(const std::string& text);
    void keyboardSelectAll();
    // With ownReads the frames read the GamePad themselves while keyboardInput hasn't fed the
    // keyboard for 100 ms, so a busy app thread doesn't leave it running on a stale sample. Off
    // until set.
    void setKeyboardOwnReads(bool ownReads);
    // Makes the system keyboard at the next frame, ahead of the first showKeyboard, so that one
    // doesn't wait on swkbd Create, which takes seconds on the console and stops the frames while
    // it runs. Nothing once it's made or while one is asked for. Any thread.
    void prepareKeyboard();
    // Where the keyboard's log lines go, from the frames' thread. Unset, they go to OSReport.
    void setKeyboardLog(std::function<void(const std::string&)>);
    // Where the lines before and after each swkbd call go, from the frames' thread: a sink that has
    // them on the card at once, so a console that hangs inside swkbd leaves the step in the log.
    // Lengths and settings only, never the text. Unset, they go to OSReport. KEYBOARD_TRACE defaults
    // on at debug; an explicit 0 turns them off, anything else turns them on.
    void setKeyboardTrace(std::function<void(const std::string&)>);
    // Where the keyboard gets the Wii Remotes' and Pro Controllers' samples, so they point at it and
    // press its keys: from(channel, status) fills status with the channel's newest KPADStatus, its
    // triggers and releases since the last call, and answers false for a channel with no
    // controller. Called from the frames' thread, once a frame per channel while the keyboard is
    // up. The first frame after the keyboard appears only drains, so the press that opened it
    // isn't a press on a key. Unset, the keyboard hears the GamePad only. Once a set returns, the
    // old callback isn't running and won't be called again, so its owner can go.
    void setKeyboardRemotes(std::function<bool(int channel, KPADStatus& status)> from);

    // For test apps, between frames: the last frame on the TV or the GamePad as 0xRRGGBBAA words,
    // a row at a time, and its width. False while the HOME menu has the display.
    bool readBack(bool tv, std::vector<uint32_t>& pixels, int& width);

    // For profiling, between frames: how long the GPU took over the last frame's layer on each
    // screen, over the whole frame and over the GamePad's page and video box (its own box alone
    // while the page is off it), in microseconds, going by timestamps it writes as it gets through
    // each part.
    struct GPUTimes {
        uint32_t tvLayer { 0 };
        uint32_t gamePadLayer { 0 };
        uint32_t frame { 0 };
        uint32_t gamePadPage { 0 };
    };
    GPUTimes gpuTimes() const;

    // A 60 fps frame's soft budget until the console measures a real one: draws, and the CPU's
    // milliseconds sending the frame's commands.
    static constexpr unsigned kDrawBudget = 1500;
    static constexpr double kDrawBudgetMs = 2.0;
    // What the frames since the last call sent the GPU: draws (copies and clears count as draws,
    // the keyboard's own don't), the CPU's milliseconds sending each frame's commands (the page
    // source's pageFrame and the keyboard's Calc left out), and context states set, the ones other
    // holders set after lockGPU included, in all and the most in one frame, and the frames past
    // the budget. Any thread.
    struct FrameCounts {
        unsigned frames { 0 };
        unsigned overBudget { 0 };
        uint64_t draws { 0 };
        unsigned mostDraws { 0 };
        double drawMs { 0 };
        double mostDrawMs { 0 };
        unsigned mostContextStates { 0 };
        // Frames idle frames let go, not in frames.
        unsigned skipped { 0 };
        // Of the frames over budget: their sending time, the part of it spent waiting on the
        // layer and layout locks and drawing the keyboard, and how many went off the core while
        // sending (a lock wait, or a thread above the frames' on their core).
        double overMs { 0 };
        double overLockMs { 0 };
        double overKeyboardMs { 0 };
        unsigned overOffCore { 0 };
    };
    FrameCounts takeFrameCounts();
    // The same as lines for the log. warning is empty unless a frame went past the budget, and
    // both are empty with no frames.
    struct CountLines {
        std::string counts;
        std::string warning;
    };
    CountLines takeCountLines();

    // GX2 takes commands from the one core that set it up, and anything else that sends it
    // commands from a thread there, like the engine's GL layer, holds this lock meanwhile, the way
    // the frames do. lockGPU says whether something other than holder had it last, which means
    // holder's context state has to go in again, since every holder sets its own before it sends
    // anything. gpuAvailable, asked while holding the lock, is false while the HOME menu has the
    // GPU or a release is taking it back. Any thread on GX2's core.
    bool lockGPU(const void* holder);
    void unlockGPU();
    bool gpuAvailable() const;

    struct State;

private:
    std::unique_ptr<State> m_state;
};

} // namespace Present
