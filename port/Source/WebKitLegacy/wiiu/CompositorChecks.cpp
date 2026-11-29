/*
 * The compositor's checks (CompositorChecks.h). Each scene builds a layer tree through
 * GraphicsLayerTextureMapper, flushes it and has its backing stores painted the way a page's
 * layers are, then TextureMapper composites it into a GL framebuffer that gets read back. Colors
 * get checked away from edges, since TextureMapper antialiases transformed ones.
 */

#include "WebKit.h"
#include "CompositorChecks.h"

#include "Biscotti.h"
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <WebCore/BitmapTexture.h>
#include <WebCore/PaintWorkersWiiU.h>
#include <WebCore/Color.h>
#include <WebCore/Document.h>
#include <WebCore/Element.h>
#include <WebCore/FilterOperation.h>
#include <WebCore/FilterOperations.h>
#include <WebCore/FloatRoundedRect.h>
#include <WebCore/FontCascade.h>
#include <WebCore/GLESWiiU.h>
#include <WebCore/Gradient.h>
#include <WebCore/GraphicsContext.h>
#include <WebCore/GraphicsLayerTextureMapper.h>
#include <WebCore/ImageBuffer.h>
#include <WebCore/LocalFrame.h>
#include <WebCore/LocalFrameInlines.h>
#include <WebCore/Page.h>
#include <WebCore/RenderBox.h>
#include <WebCore/RenderLayer.h>
#include <WebCore/RenderLayerScrollableArea.h>
#include <WebCore/Scrollbar.h>
#include <WebCore/Settings.h>
#include <WebCore/TextureMapper.h>
#include <WebCore/TextRun.h>
#include <WebCore/TextureMapperLayer.h>
#include <WebCore/TransformationMatrix.h>
#include <WebCore/VideoHoleWiiU.h>
#include <coreinit/debug.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <wtf/MonotonicTime.h>

namespace Biscotti {

namespace {

using namespace WebCore;

constexpr int kSize = 256;

double nowMilliseconds()
{
    return OSTicksToMicroseconds(OSGetSystemTime()) / 1000.0;
}

Color rgba(uint8_t red, uint8_t green, uint8_t blue, uint8_t alpha = 255)
{
    return SRGBA<uint8_t> { red, green, blue, alpha };
}

// A layer's client, which paints its contents with whatever the scene gave it and counts how often
// and how much.
class Painter final : public GraphicsLayerClient {
public:
    using Paint = std::function<void(GraphicsContext&, const FloatSize&)>;

    explicit Painter(Paint paint)
        : m_paint(std::move(paint))
    {
    }

    void paintContents(const GraphicsLayer* layer, GraphicsContext& context, const FloatRect& clip, OptionSet<GraphicsLayerPaintBehavior>) final
    {
        ++paints;
        pixels += static_cast<unsigned long long>(clip.width() * clip.height());
        if (m_paint)
            m_paint(context, layer->size());
    }

    float deviceScaleFactor() const final { return scale; }

    unsigned paints { 0 };
    // The area of the rects each paint was asked for.
    unsigned long long pixels { 0 };
    // The layer's contents scale.
    float scale { 1 };

private:
    Paint m_paint;
};

Painter::Paint fill(const Color& color)
{
    return [color](GraphicsContext& context, const FloatSize& size) {
        context.fillRect(FloatRect(FloatPoint(), size), color);
    };
}

// A scene's layers and the clients that paint them, which have to outlive them.
class Scene {
public:
    Scene()
    {
        m_painters.push_back(std::make_unique<Painter>(Painter::Paint()));
        m_root = GraphicsLayer::create(nullptr, *m_painters.back());
        m_root->setSize(FloatSize(kSize, kSize));
    }

    ~Scene()
    {
        m_root->removeAllChildren();
        m_root = nullptr;
    }

    GraphicsLayer& root() { return *m_root; }
    GraphicsLayerTextureMapper& textureMapperRoot() { return downcast<GraphicsLayerTextureMapper>(*m_root); }

    // A layer at rect in its parent, painted by paint when there is one.
    GraphicsLayer& add(GraphicsLayer& parent, const FloatRect& rect, Painter::Paint paint = { }, Painter** painter = nullptr)
    {
        bool draws = !!paint;
        m_painters.push_back(std::make_unique<Painter>(std::move(paint)));
        if (painter)
            *painter = m_painters.back().get();
        auto layer = GraphicsLayer::create(nullptr, *m_painters.back());
        layer->setPosition(rect.location());
        layer->setSize(rect.size());
        layer->setDrawsContent(draws);
        if (draws)
            layer->setNeedsDisplay();
        GraphicsLayer& added = layer.get();
        parent.addChild(WTFMove(layer));
        return added;
    }

    // A layer filled with a color by the compositor alone, no backing store. Its contents get
    // clipped to their clipping rect, which WebCore always sets along with the contents rect.
    GraphicsLayer& solid(GraphicsLayer& parent, const FloatRect& rect, const Color& color)
    {
        GraphicsLayer& layer = add(parent, rect);
        layer.setContentsToSolidColor(color);
        layer.setContentsRect(FloatRect(FloatPoint(), rect.size()));
        layer.setContentsClippingRect(FloatRoundedRect(FloatRect(FloatPoint(), rect.size())));
        return layer;
    }

private:
    std::vector<std::unique_ptr<Painter>> m_painters;
    RefPtr<GraphicsLayer> m_root;
};

// The box a scene clears for video, on one of its layers, with its content box in that layer's
// pixels, and what the composite said it cleared.
struct VideoHole {
    GraphicsLayer* layer { nullptr };
    FloatRect contentBox;
    bool cleared { false };
    FloatRect box;
};

class Compositor {
public:
    Compositor()
    {
        m_textureMapper = TextureMapper::create();
        glGenTextures(1, &m_texture);
        glBindTexture(GL_TEXTURE_2D, m_texture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, kSize, kSize, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        // TextureMapper clips through the stencil buffer of whatever it draws into, the way a GL
        // window has one.
        glGenRenderbuffers(1, &m_depthStencil);
        glBindRenderbuffer(GL_RENDERBUFFER, m_depthStencil);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8_OES, kSize, kSize);
        glGenFramebuffers(1, &m_framebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, m_framebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_texture, 0);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, m_depthStencil);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, m_depthStencil);
    }

    ~Compositor()
    {
        m_textureMapper = nullptr;
        glDeleteFramebuffers(1, &m_framebuffer);
        glDeleteRenderbuffers(1, &m_depthStencil);
        glDeleteTextures(1, &m_texture);
    }

    // Layers get painted only near the view, the way a page's are, unless a scene asks for them
    // whole.
    void paintWholeLayers(bool whole) { m_wholeLayers = whole; }

    // One frame of the scene, the way a page's compositing would put it together, read back into
    // the result. Keeps the times.
    void composite(Scene& scene, CompositorScene& result, VideoHole* hole = nullptr)
    {
        double start = nowMilliseconds();
        scene.root().flushCompositingState(FloatRect(0, 0, kSize, kSize));
        auto& layer = scene.textureMapperRoot().layer();
        layer.applyAnimationsRecursively(MonotonicTime::now());
        layer.prepareForPainting(*m_textureMapper);
        if (m_wholeLayers)
            scene.textureMapperRoot().updateBackingStoreIncludingSubLayers(*m_textureMapper);
        else
            scene.textureMapperRoot().updateBackingStoreIncludingSubLayers(*m_textureMapper, FloatRect(0, 0, kSize, kSize));
        glBindFramebuffer(GL_FRAMEBUFFER, m_framebuffer);
        glViewport(0, 0, kSize, kSize);
        glDisable(GL_SCISSOR_TEST);
        glClearColor(0, 0, 0, 0);
        glClearStencil(0);
        // TextureMapper leaves the stencil write mask off after a clip, and a clear keeps to it.
        glStencilMask(0xff);
        glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        m_textureMapper->beginPainting(TextureMapper::FlipY::Yes);
        if (hole)
            setVideoHoleLayer(&downcast<GraphicsLayerTextureMapper>(*hole->layer).layer(), hole->contentBox);
        layer.paint(*m_textureMapper);
        m_textureMapper->endPainting();
        if (hole)
            hole->cleared = takeVideoHoleBox(hole->box);
        double cpu = nowMilliseconds();
        glFinish();
        double done = nowMilliseconds();
        result.cpuMilliseconds = cpu - start;
        result.totalMilliseconds = done - start;
        result.width = result.height = kSize;
        result.pixels.resize(kSize * kSize);
        glBindFramebuffer(GL_FRAMEBUFFER, m_framebuffer);
        glReadPixels(0, 0, kSize, kSize, GL_RGBA, GL_UNSIGNED_BYTE, result.pixels.data());
    }

private:
    std::unique_ptr<TextureMapper> m_textureMapper;
    bool m_wholeLayers { false };
    GLuint m_texture { 0 };
    GLuint m_depthStencil { 0 };
    GLuint m_framebuffer { 0 };
};

class Checker {
public:
    explicit Checker(CompositorScene& scene)
        : m_scene(scene)
    {
    }

    // The pixel at x, y within tolerance of 0xRRGGBBAA in every channel.
    void expect(const char* what, int x, int y, uint32_t wanted, int tolerance = 3)
    {
        ++m_scene.checks;
        uint32_t got = m_scene.pixels[y * m_scene.width + x];
        for (int shift = 0; shift < 32; shift += 8) {
            int want = (wanted >> shift) & 0xff;
            int have = (got >> shift) & 0xff;
            if (std::abs(want - have) > tolerance) {
                fail(what, x, y, "%08x", wanted, got);
                return;
            }
        }
    }

    // One channel of the pixel (0 red to 3 alpha) somewhere from low to high.
    void expectBetween(const char* what, int x, int y, int channel, int low, int high)
    {
        ++m_scene.checks;
        uint32_t got = m_scene.pixels[y * m_scene.width + x];
        int have = (got >> (24 - channel * 8)) & 0xff;
        if (have < low || have > high) {
            char wanted[40];
            snprintf(wanted, sizeof(wanted), "channel %d in %d..%d", channel, low, high);
            fail(what, x, y, wanted, 0, got);
        }
    }

    void expectTrue(const char* what, bool ok)
    {
        ++m_scene.checks;
        if (!ok)
            m_scene.failures.push_back(what);
    }

private:
    void fail(const char* what, int x, int y, const char* format, uint32_t wanted, uint32_t got)
    {
        char wantedText[48];
        snprintf(wantedText, sizeof(wantedText), format, wanted);
        char line[160];
        snprintf(line, sizeof(line), "%s at %d,%d: wanted %s, got %08x", what, x, y, wantedText, got);
        m_scene.failures.push_back(line);
    }

    CompositorScene& m_scene;
};

constexpr uint32_t kClear = 0x00000000;
constexpr uint32_t kRed = 0xff0000ff;
constexpr uint32_t kGreen = 0x00ff00ff;
constexpr uint32_t kBlue = 0x0000ffff;
constexpr uint32_t kYellow = 0xffff00ff;
constexpr uint32_t kWhite = 0xffffffff;

// A color for each band of a tall layer, 0xRRGGBBAA, a different one for each.
uint32_t band(int index)
{
    return ((index * 53 + 40) & 0xff) << 24 | ((index * 97 + 20) & 0xff) << 16 | ((index * 29 + 90) & 0xff) << 8 | 0xff;
}

// Where layers land, and which way up: a painted layer, a solid color one, and one painted green
// over yellow, which comes out flipped if the GL layer's rows run the wrong way.
void placement(Compositor& compositor, CompositorScene& result)
{
    Scene scene;
    scene.add(scene.root(), FloatRect(16, 32, 64, 48), fill(Color::red));
    scene.solid(scene.root(), FloatRect(128, 16, 32, 32), Color::blue);
    scene.add(scene.root(), FloatRect(32, 128, 64, 64), [](GraphicsContext& context, const FloatSize& size) {
        context.fillRect(FloatRect(0, 0, size.width(), size.height() / 2), rgba(0, 255, 0));
        context.fillRect(FloatRect(0, size.height() / 2, size.width(), size.height() / 2), Color::yellow);
    });
    compositor.composite(scene, result);
    Checker check(result);
    check.expect("the painted layer", 48, 56, kRed);
    check.expect("its top left pixel", 16, 32, kRed);
    check.expect("its bottom right pixel", 79, 79, kRed);
    check.expect("left of it", 15, 56, kClear);
    check.expect("above it", 48, 31, kClear);
    check.expect("right of it", 80, 56, kClear);
    check.expect("below it", 48, 80, kClear);
    check.expect("the solid color layer", 144, 32, kBlue);
    check.expect("the top half", 64, 140, kGreen);
    check.expect("the bottom half", 64, 180, kYellow);
    check.expect("nothing", 200, 100, kClear);
}

// Opacity over an opaque layer, premultiplied the way WebCore blends.
void opacity(Compositor& compositor, CompositorScene& result)
{
    Scene scene;
    scene.add(scene.root(), FloatRect(32, 32, 192, 192), fill(Color::white));
    scene.add(scene.root(), FloatRect(64, 64, 64, 64), fill(Color::red)).setOpacity(0.5);
    scene.solid(scene.root(), FloatRect(160, 64, 32, 32), Color::blue).setOpacity(0.25);
    compositor.composite(scene, result);
    Checker check(result);
    check.expect("half red over white", 96, 96, 0xff8080ff);
    check.expect("a quarter blue over white", 176, 80, 0xbfbfffff);
    check.expect("white", 40, 40, kWhite);
    check.expect("nothing", 10, 10, kClear);
}

// A square turned 30 degrees clockwise about its middle, drawn with its edges antialiased.
void rotation(Compositor& compositor, CompositorScene& result)
{
    Scene scene;
    GraphicsLayer& square = scene.add(scene.root(), FloatRect(78, 78, 100, 100), fill(Color::blue));
    TransformationMatrix turn;
    turn.rotate(30);
    square.setTransform(turn);
    compositor.composite(scene, result);
    Checker check(result);
    check.expect("the middle", 128, 128, kBlue);
    check.expect("along its turned x axis", 162, 148, kBlue);
    check.expect("along its turned y axis", 108, 162, kBlue);
    check.expect("near a corner, which only a clockwise turn reaches", 145, 192, kBlue);
    check.expect("the corner it turned away from", 80, 80, kClear);
}

// A child three ways clipped: by a parent's bounds (scissor), by a turned parent's bounds
// (stencil) and by a rounded rect (the shader).
void clipping(Compositor& compositor, CompositorScene& result)
{
    Scene scene;
    GraphicsLayer& box = scene.add(scene.root(), FloatRect(16, 16, 96, 96));
    box.setMasksToBounds(true);
    scene.add(box, FloatRect(-32, -32, 160, 160), fill(rgba(0, 255, 0)));

    GraphicsLayer& turned = scene.add(scene.root(), FloatRect(144, 16, 96, 96));
    TransformationMatrix turn;
    turn.rotate(45);
    turned.setTransform(turn);
    turned.setMasksToBounds(true);
    scene.add(turned, FloatRect(-48, -48, 192, 192), fill(rgba(0, 255, 0)));

    GraphicsLayer& rounded = scene.add(scene.root(), FloatRect(16, 144, 96, 96));
    rounded.setContentsClippingRect(FloatRoundedRect(FloatRect(0, 0, 96, 96), FloatRoundedRect::Radii(32)));
    rounded.setContentsRectClipsDescendants(true);
    scene.add(rounded, FloatRect(0, 0, 96, 96), fill(rgba(0, 255, 0)));

    compositor.composite(scene, result);
    Checker check(result);
    check.expect("inside the box", 20, 20, kGreen);
    check.expect("outside the box", 10, 10, kClear);
    check.expect("right of the box", 115, 60, kClear);
    check.expect("the turned box's middle", 192, 64, kGreen);
    check.expect("the corner the turned box left", 146, 18, kClear);
    check.expect("the rounded box's middle", 64, 192, kGreen);
    check.expect("the middle of its left edge", 18, 192, kGreen);
    check.expect("inside its rounded corner", 18, 146, kClear);
}

// A group at half opacity, whose children overlap: it goes through a surface of its own and comes
// out as one, not as two see-through layers. A flipped surface puts the red where there's none.
void group(Compositor& compositor, CompositorScene& result)
{
    Scene scene;
    scene.add(scene.root(), FloatRect(32, 32, 192, 192), fill(Color::white));
    GraphicsLayer& half = scene.add(scene.root(), FloatRect(48, 48, 160, 160));
    half.setOpacity(0.5);
    scene.add(half, FloatRect(0, 0, 100, 80), fill(Color::red));
    scene.add(half, FloatRect(60, 40, 100, 80), fill(Color::blue));
    compositor.composite(scene, result);
    Checker check(result);
    check.expect("red alone", 68, 68, 0xff8080ff);
    check.expect("blue alone", 188, 148, 0x8080ffff);
    check.expect("where they overlap, blue alone", 128, 108, 0x8080ffff);
    check.expect("white below the group's children", 68, 190, kWhite);
}

// Filters: grayscale, blur and drop shadow, each through intermediate surfaces.
void filters(Compositor& compositor, CompositorScene& result)
{
    Scene scene;
    GraphicsLayer& gray = scene.add(scene.root(), FloatRect(16, 16, 64, 64), fill(Color::red));
    gray.setFilters(FilterOperations({ BasicColorMatrixFilterOperation::create(1, FilterOperation::Type::Grayscale) }));

    GraphicsLayer& blurred = scene.add(scene.root(), FloatRect(112, 16, 64, 64), [](GraphicsContext& context, const FloatSize& size) {
        context.fillRect(FloatRect(0, 0, size.width() / 2, size.height()), Color::black);
        context.fillRect(FloatRect(size.width() / 2, 0, size.width() / 2, size.height()), Color::white);
    });
    blurred.setFilters(FilterOperations({ BlurFilterOperation::create(Length(4, LengthType::Fixed)) }));

    GraphicsLayer& shadowed = scene.add(scene.root(), FloatRect(48, 144, 48, 48), fill(Color::white));
    shadowed.setFilters(FilterOperations({ DropShadowFilterOperation::create(IntPoint(12, 12), 2, Color::black) }));

    compositor.composite(scene, result);
    Checker check(result);
    check.expect("red in grayscale", 48, 48, 0x363636ff, 4);
    check.expectBetween("the blurred edge", 144, 48, 0, 50, 205);
    check.expectBetween("well into the black", 120, 48, 0, 0, 30);
    check.expectBetween("well into the white", 168, 48, 0, 225, 255);
    check.expect("the shadowed square", 60, 160, kWhite);
    check.expectBetween("its shadow", 102, 198, 3, 128, 255);
    check.expectBetween("black in its shadow", 102, 198, 0, 0, 20);
}

// A layer moved after its first frame: the compositor moves it without painting it again.
void moveWithoutPainting(Compositor& compositor, CompositorScene& result)
{
    Scene scene;
    Painter* painter = nullptr;
    GraphicsLayer& moved = scene.add(scene.root(), FloatRect(16, 16, 64, 64), fill(Color::red), &painter);
    CompositorScene first;
    compositor.composite(scene, first);
    moved.setPosition(FloatPoint(144, 144));
    compositor.composite(scene, result);
    Checker check(result);
    check.expect("where it went", 176, 176, kRed);
    check.expect("where it was", 48, 48, kClear);
    check.expectTrue("painted once", painter && painter->paints == 1);
}

// A player's box: a green border 8 wide around a content box that's cleared, the way a page's
// video box paints.
void paintPlayerBox(GraphicsContext& context, const FloatSize& size)
{
    context.fillRect(FloatRect(FloatPoint(), size), rgba(0, 255, 0));
    context.clearRect(FloatRect(8, 8, size.width() - 16, size.height() - 16));
}

// The video's box on a layer of its own over two others: what's under its content box gets
// cleared, while its border, a bar it paints after the clear and a layer over it all stay. The
// composite reports the box in the frame's pixels.
void videoHole(Compositor& compositor, CompositorScene& result)
{
    Scene scene;
    scene.add(scene.root(), FloatRect(16, 16, 224, 224), fill(Color::white));
    scene.solid(scene.root(), FloatRect(32, 32, 64, 64), Color::red);
    GraphicsLayer& box = scene.add(scene.root(), FloatRect(48, 48, 144, 112), [](GraphicsContext& context, const FloatSize& size) {
        paintPlayerBox(context, size);
        context.fillRect(FloatRect(8, size.height() - 24, size.width() - 16, 16), Color::blue);
    });
    scene.solid(scene.root(), FloatRect(160, 64, 48, 32), Color::yellow);
    VideoHole hole { &box, FloatRect(8, 8, 128, 96) };
    compositor.composite(scene, result, &hole);
    Checker check(result);
    check.expect("the red layer under the box, cleared", 64, 64, kClear);
    check.expect("the white under the box, cleared", 120, 100, kClear);
    check.expect("the box's border", 52, 100, kGreen);
    check.expect("the bar painted after the clear", 120, 144, kBlue);
    check.expect("the layer over the box", 176, 80, kYellow);
    check.expect("the red layer outside the box", 40, 40, kRed);
    check.expect("white outside the box", 220, 220, kWhite);
    check.expectTrue("the box reported, where it was cleared", hole.cleared && hole.box == FloatRect(56, 56, 128, 96));
}

// The box at half opacity, moved by a transform, and cut off by its parent's bounds: what's
// under it is cleared by half, not past the parent's edge, and the box reported is where the
// transform put it.
void fadedVideoHole(Compositor& compositor, CompositorScene& result)
{
    Scene scene;
    scene.add(scene.root(), FloatRect(16, 16, 224, 224), fill(Color::white));
    GraphicsLayer& clip = scene.add(scene.root(), FloatRect(0, 0, 128, 256));
    clip.setMasksToBounds(true);
    GraphicsLayer& box = scene.add(clip, FloatRect(32, 64, 128, 96), paintPlayerBox);
    box.setOpacity(0.5);
    TransformationMatrix move;
    move.translate(16, 32);
    box.setTransform(move);
    VideoHole hole { &box, FloatRect(8, 8, 112, 80) };
    compositor.composite(scene, result, &hole);
    Checker check(result);
    check.expect("white under the box, half cleared", 80, 140, 0x80808080);
    check.expect("the border at half opacity over white", 52, 140, 0x80ff80ff);
    check.expect("white under the box past the parent's edge", 160, 140, kWhite);
    check.expectTrue("the box reported, moved", hole.cleared && hole.box == FloatRect(56, 104, 112, 80));
}

// The box in a group at half opacity whose children mostly overlap, which all goes through a
// surface of its own: the clear only reaches the surface, and no box gets reported.
void videoHoleInGroup(Compositor& compositor, CompositorScene& result)
{
    Scene scene;
    scene.add(scene.root(), FloatRect(16, 16, 224, 224), fill(Color::white));
    GraphicsLayer& half = scene.add(scene.root(), FloatRect(32, 32, 160, 160));
    half.setOpacity(0.5);
    scene.add(half, FloatRect(0, 0, 128, 128), fill(Color::red));
    GraphicsLayer& box = scene.add(half, FloatRect(16, 16, 128, 128), paintPlayerBox);
    VideoHole hole { &box, FloatRect(8, 8, 112, 112) };
    compositor.composite(scene, result, &hole);
    Checker check(result);
    check.expect("white under the group", 100, 100, kWhite);
    check.expect("red alone at half opacity", 40, 40, 0xff8080ff);
    check.expectTrue("no box reported", !hole.cleared);
}

// How far apart two boxes' edges are, in pixels.
float edgesApart(const FloatRect& a, const FloatRect& b)
{
    return std::max({ std::abs(a.x() - b.x()), std::abs(a.y() - b.y()), std::abs(a.maxX() - b.maxX()), std::abs(a.maxY() - b.maxY()) });
}

// The box inside a layer clipped to its bounds whose contents scroll by its bounds origin, the way
// a composited scroller's do, 3 pixels a frame the way the stick scrolls. Each frame clears the box
// where that frame's scroll put it and reports it there.
void videoHoleScrolled(Compositor& compositor, CompositorScene& result)
{
    Scene scene;
    scene.add(scene.root(), FloatRect(16, 16, 224, 224), fill(Color::white));
    GraphicsLayer& scroller = scene.add(scene.root(), FloatRect(32, 32, 192, 192));
    scroller.setMasksToBounds(true);
    GraphicsLayer& box = scene.add(scroller, FloatRect(16, 48, 128, 96), paintPlayerBox);
    Checker check(result);
    constexpr int kFrames = 6;
    float most = 0;
    int reported = 0;
    for (int frame = 0; frame < kFrames; ++frame) {
        int scroll = frame * 3;
        scroller.syncBoundsOrigin(FloatPoint(0, scroll));
        VideoHole hole { &box, FloatRect(8, 8, 112, 80) };
        compositor.composite(scene, result, &hole);
        FloatRect wanted(56, 88 - scroll, 112, 80);
        if (hole.cleared) {
            ++reported;
            most = std::max(most, edgesApart(hole.box, wanted));
        }
        check.expect("white under the box's top row, cleared", 112, 88 - scroll, kClear);
        check.expect("the box's border over its top row", 112, 86 - scroll, kGreen);
        check.expect("white just over the box", 112, 78 - scroll, kWhite);
        check.expect("white just under the box", 112, 177 - scroll, kWhite);
    }
    char what[120];
    snprintf(what, sizeof(what), "each of %d frames reported the box where its scroll put it: %d did, %.0f px off at most", kFrames,
        reported, most);
    check.expectTrue(what, reported == kFrames && !most);
}

// The box in a group a transform moves, which needs no surface of its own: the clear goes through
// the group's transform and the box's position, over the group's other child and what's under the
// group, and the box reported is where both put it.
void videoHoleInMovedGroup(Compositor& compositor, CompositorScene& result)
{
    Scene scene;
    scene.add(scene.root(), FloatRect(16, 16, 224, 224), fill(Color::white));
    GraphicsLayer& group = scene.add(scene.root(), FloatRect(32, 32, 160, 160));
    TransformationMatrix move;
    move.translate(24, 16);
    group.setTransform(move);
    scene.add(group, FloatRect(0, 0, 64, 64), fill(Color::red));
    GraphicsLayer& box = scene.add(group, FloatRect(16, 48, 128, 96), paintPlayerBox);
    VideoHole hole { &box, FloatRect(8, 8, 112, 80) };
    compositor.composite(scene, result, &hole);
    Checker check(result);
    check.expect("the group's red under the box, cleared", 100, 108, kClear);
    check.expect("white under the box, cleared", 136, 144, kClear);
    check.expect("the group's red outside the box", 60, 60, kRed);
    check.expect("the box's border", 76, 150, kGreen);
    check.expect("white outside the group", 220, 220, kWhite);
    check.expectTrue("the box reported, moved by the group", hole.cleared && hole.box == FloatRect(80, 104, 112, 80));
}

// A page through a View, the way an app composites one, with script off: WebCore lays it out and
// gives it layers, the View composites them into its texture, and that gets read back. Then the
// video box goes on a block in the page's flow, which has no layer of its own until then. It runs
// last, so the scenes before it have reported whatever happens to it.
constexpr char kCompositedPage[] = R"(<!doctype html>
<style>
body { margin: 0; background: #ffffff; }
#red { position: absolute; left: 16px; top: 16px; width: 64px; height: 48px; background: #ff0000; }
#moved { position: absolute; left: 112px; top: 16px; width: 64px; height: 64px; background: #00ff00;
    will-change: transform; transform: translate(16px, 8px); }
#box { margin: 128px 0 0 32px; width: 96px; height: 64px; padding: 8px; background: #ffff00; }
#blue { position: absolute; left: 176px; top: 160px; width: 64px; height: 64px; background: #0000ff; }
</style>
<div id=red></div><div id=moved></div><div id=box></div><div id=blue></div>)";

// Runs the engine and composite() until the View draws or the time runs out, then reads back what it
// drew and tells the View the frame is shown, which frees its other texture. composite() leaves the
// framebuffer it drew into bound.
bool compositeView(View& view, CompositorScene& result, const std::function<bool()>& ready)
{
    double start = nowMilliseconds();
    while (nowMilliseconds() - start < 10000) {
        iterate();
        if (ready() && view.composite()) {
            result.width = result.height = kSize;
            result.pixels.resize(kSize * kSize);
            glReadPixels(0, 0, kSize, kSize, GL_RGBA, GL_UNSIGNED_BYTE, result.pixels.data());
            view.textureShown(view.compositedTexture(), 0);
            return true;
        }
        OSSleepTicks(OSMillisecondsToTicks(5));
    }
    return false;
}

void compositedPage(Compositor&, CompositorScene& result)
{
    bool loaded = false;
    ViewClient client;
    client.loadFinished = [&] { loaded = true; };
    View view(kSize, kSize, std::move(client), nullptr, 0);
    RefPtr<Page> page;
    Page::forEachPage([&](Page& each) { page = &each; });
    if (page)
        page->settings().setScriptEnabled(false);
    view.setCompositing(true);
    view.loadHTML(kCompositedPage, "https://compositor.checks/");

    Checker check(result);
    double start = nowMilliseconds();
    bool drew = compositeView(view, result, [&] { return loaded; });
    result.cpuMilliseconds = result.totalMilliseconds = nowMilliseconds() - start;
    check.expectTrue("the page composited", drew);
    if (!drew)
        return;
    check.expect("a box", 48, 40, kRed);
    check.expect("a box with a layer of its own, where its transform put it", 160, 56, kGreen);
    check.expect("where the transform moved it from", 120, 48, kWhite);
    check.expect("the block that becomes the video box", 88, 168, kYellow);
    check.expect("another box", 208, 192, kBlue);
    check.expect("the page's background", 240, 8, kWhite);

    RefPtr frame = page ? page->localMainFrame() : nullptr;
    RefPtr document = frame ? frame->document() : nullptr;
    RefPtr box = document ? document->getElementById(AtomString("box"_s)) : nullptr;
    check.expectTrue("the block found", !!box);
    if (!box)
        return;
    setVideoHole(box.get());
    drew = compositeView(view, result, [] { return true; });
    int x = 0, y = 0, width = 0, height = 0;
    bool boxShown = view.videoRect(x, y, width, height);
    setVideoHole(nullptr);
    check.expectTrue("the page composited with the video box", drew);
    if (!drew)
        return;
    check.expect("the video box, cleared through the page's background", 88, 168, kClear);
    check.expect("its padding", 34, 130, kYellow);
    check.expect("the box still there", 48, 40, kRed);
    check.expectTrue("videoRect, the box it cleared", boxShown && x == 40 && y == 136 && width == 96 && height == 64);
}

// A page whose content scrolls inside an element, the way Starshot's does, with script off. The
// element's contents get a layer of their own, scrolling moves it, and a small step paints nothing
// but the scrollbars, whose thumb moves.
constexpr uint32_t kScrolledColors[] = { kRed, kGreen, kBlue, kYellow };
constexpr char kScrolledPage[] = R"(<!doctype html>
<style>
body { margin: 0; background: #ffffff; }
#scroller { position: absolute; left: 0; top: 0; width: 256px; height: 128px; overflow: scroll; }
#scroller div { height: 100px; }
.r { background: #ff0000; } .g { background: #00ff00; } .b { background: #0000ff; } .y { background: #ffff00; }
</style>
<div id=scroller>
<div class=r></div><div class=g></div><div class=b></div><div class=y></div><div class=r></div>
<div class=g></div><div class=b></div><div class=y></div><div class=r></div><div class=g></div>
<div class=b></div><div class=y></div><div class=r></div><div class=g></div><div class=b></div>
<div class=y></div><div class=r></div><div class=g></div><div class=b></div><div class=y></div>
</div>)";

void scrolledPage(Compositor&, CompositorScene& result)
{
    bool loaded = false;
    ViewClient client;
    client.loadFinished = [&] { loaded = true; };
    View view(kSize, kSize, std::move(client), nullptr, 0);
    RefPtr<Page> page;
    Page::forEachPage([&](Page& each) { page = &each; });
    if (page)
        page->settings().setScriptEnabled(false);
    view.setCompositing(true);
    view.loadHTML(kScrolledPage, "https://compositor.checks/");

    Checker check(result);
    double start = nowMilliseconds();
    bool drew = compositeView(view, result, [&] { return loaded; });
    result.cpuMilliseconds = result.totalMilliseconds = nowMilliseconds() - start;
    check.expectTrue("the page composited", drew);
    if (!drew)
        return;
    check.expect("the first block", 64, 20, kScrolledColors[0]);
    RefPtr frame = page ? page->localMainFrame() : nullptr;
    RefPtr document = frame ? frame->document() : nullptr;
    RefPtr scroller = document ? document->getElementById(AtomString("scroller"_s)) : nullptr;
    check.expectTrue("the scroller found", !!scroller);
    if (!scroller)
        return;

    // Block n spans n * 100 to n * 100 + 100 of the scrolled content.
    auto blockAt = [](int contentY) { return kScrolledColors[(contentY / 100) % 4]; };
    scroller->setScrollTop(300);
    drew = compositeView(view, result, [] { return true; });
    check.expectTrue("the page composited after a scroll to 300", drew);
    auto* box = dynamicDowncast<RenderBox>(scroller->renderer());
    auto* scrollableArea = box && box->layer() ? box->layer()->scrollableArea() : nullptr;
    check.expectTrue("the scroller scrolls on the compositor", scrollableArea && scrollableArea->usesCompositedScrolling());
    check.expect("the block at 320, scrolled to 300", 64, 20, blockAt(320));
    check.expect("the block at 410, scrolled to 300", 64, 110, blockAt(410));

    scroller->setScrollTop(310);
    drew = compositeView(view, result, [] { return true; });
    check.expectTrue("the page composited after a step to 310", drew);
    auto costs = view.lastCompositeCosts();
    unsigned long long scrollbarPixels = 0;
    if (scrollableArea) {
        for (auto* scrollbar : { scrollableArea->horizontalScrollbar(), scrollableArea->verticalScrollbar() }) {
            if (scrollbar)
                scrollbarPixels += static_cast<unsigned long long>(scrollbar->width()) * scrollbar->height();
        }
        auto corner = scrollableArea->scrollCornerRect();
        scrollbarPixels += static_cast<unsigned long long>(corner.width()) * corner.height();
    }
    auto& name = costs.biggestPaintLayerName;
    bool scrollbarsOnly = !costs.paintedPixels
        || (costs.paintedPixels <= scrollbarPixels && (name.find("scrollbar") != std::string::npos || name == "scroll corner"));
    char what[192];
    snprintf(what, sizeof(what), "a 10 px step painted the scrollbars' %llu pixels at most, and %llu were, most of them in \"%s\"",
        scrollbarPixels, costs.paintedPixels, name.c_str());
    check.expectTrue(what, scrollbarsOnly);
    check.expect("the block at 395, stepped to 310", 64, 85, blockAt(395));
    check.expect("the block at 405, stepped to 310", 64, 95, blockAt(405));
}

// A layer much taller than a tile that grows twice, the way a page's document does as it loads,
// shown a piece at a time by moving it the way a scroll does. The first growth marks only part of
// what it adds as dirty, and the second nothing at all. Tiles that were painted keep what they
// have, the tiles along the edge that changed or came new get painted whole, and every band shows
// its own color. Then it shrinks, and nothing shows past its new bottom. The layer gets painted
// whole, far from the view too, so this is about the tiles themselves.
void growingLayer(Compositor& compositor, CompositorScene& result)
{
    constexpr int bandHeight = 100;
    compositor.paintWholeLayers(true);
    Scene scene;
    Painter* painter = nullptr;
    GraphicsLayer& tall = scene.add(scene.root(), FloatRect(0, 0, 64, 1400),
        [](GraphicsContext& context, const FloatSize& size) {
            for (int top = 0; top < size.height(); top += bandHeight) {
                uint32_t color = band(top / bandHeight);
                context.fillRect(FloatRect(0, top, size.width(), bandHeight), rgba(color >> 24, color >> 16, color >> 8));
            }
        },
        &painter);
    CompositorScene frame;
    compositor.composite(scene, frame);
    unsigned first = painter->paints;
    tall.setSize(FloatSize(64, 1800));
    tall.setNeedsDisplayInRect(FloatRect(0, 1400, 64, 100));
    compositor.composite(scene, frame);
    unsigned second = painter->paints - first;
    tall.setSize(FloatSize(64, 2100));
    compositor.composite(scene, frame);
    unsigned third = painter->paints - first - second;

    Checker check(result);
    char what[112];
    snprintf(what, sizeof(what), "three 512 px tiles painted at first, and %u were", first);
    check.expectTrue(what, first == 3);
    snprintf(what, sizeof(what), "the tile the first growth changed and the one it added painted whole, and %u were", second);
    check.expectTrue(what, second == 2);
    snprintf(what, sizeof(what), "the same for the second, with nothing marked dirty, and %u were", third);
    check.expectTrue(what, third == 2);
    double cpu = 0;
    double total = 0;
    for (int offset : { 0, 400, 900, 1300, 1700, 1850 }) {
        tall.setPosition(FloatPoint(0, -offset));
        compositor.composite(scene, result);
        cpu += result.cpuMilliseconds;
        total += result.totalMilliseconds;
        for (int y : { 20, 220 }) {
            snprintf(what, sizeof(what), "the band at %d", offset + y);
            check.expect(what, 32, y, band((offset + y) / bandHeight));
        }
    }
    check.expectTrue("nothing painted while it moved", painter->paints == first + second + third);
    result.cpuMilliseconds = cpu / 6;
    result.totalMilliseconds = total / 6;

    unsigned before = painter->paints;
    tall.setSize(FloatSize(64, 600));
    tall.setPosition(FloatPoint(0, -400));
    CompositorScene shrunk;
    compositor.composite(scene, shrunk);
    snprintf(what, sizeof(what), "the tile the shrink changed painted whole, and %u were", painter->paints - before);
    check.expectTrue(what, painter->paints == before + 1);
    Checker checkShrunk(shrunk);
    checkShrunk.expect("the band at 560, in the tile the shrink changed", 32, 160, band(5));
    checkShrunk.expect("nothing past its new bottom", 32, 220, kClear);
    tall.setPosition(FloatPoint(0, -1000));
    compositor.composite(scene, shrunk);
    checkShrunk.expect("nothing where its tiles were", 32, 120, kClear);
    result.checks += shrunk.checks;
    result.failures.insert(result.failures.end(), shrunk.failures.begin(), shrunk.failures.end());
    compositor.paintWholeLayers(false);
}

// A layer several views tall, the way a page's document is, moved down and back and grown while
// away, with the view and a view on every side of it counting as near. Only tiles near the view
// get painted and hold textures, tiles moved away give theirs back, what changed far away shows
// once it's near again, and so does what the layer grew by.
void layerNearView(Compositor& compositor, CompositorScene& result)
{
    constexpr int bandHeight = 100;
    // 64x512 tiles of four bytes a pixel, a little over three of them.
    constexpr size_t mostMemory = 64 * 512 * 4 * 3 + 64 * 1024;
    auto baseMemory = WebCore::GLESWiiU::counts().memory;
    int shift = 0;
    Scene scene;
    Painter* painter = nullptr;
    GraphicsLayer& tall = scene.add(scene.root(), FloatRect(0, 0, 64, 3000),
        [&shift](GraphicsContext& context, const FloatSize& size) {
            for (int top = 0; top < size.height(); top += bandHeight) {
                uint32_t color = band(top / bandHeight + shift);
                context.fillRect(FloatRect(0, top, size.width(), bandHeight), rgba(color >> 24, color >> 16, color >> 8));
            }
        },
        &painter);
    Checker check(result);
    auto show = [&](int offset, const char* where, unsigned paints) {
        tall.setPosition(FloatPoint(0, -offset));
        compositor.composite(scene, result);
        char what[96];
        snprintf(what, sizeof(what), "%s: %u tiles painted in all, and %u were", where, paints, painter->paints);
        check.expectTrue(what, painter->paints == paints);
        snprintf(what, sizeof(what), "%s: at most three tiles' textures", where);
        check.expectTrue(what, WebCore::GLESWiiU::counts().memory - baseMemory <= mostMemory);
        for (int y : { 20, 180 }) {
            snprintf(what, sizeof(what), "%s: the band at %d", where, offset + y);
            check.expect(what, 32, y, band((offset + y) / bandHeight + shift));
        }
    };
    show(0, "at the top", 1);
    show(1400, "moved down", 3);
    shift = 7;
    tall.setNeedsDisplayInRect(FloatRect(0, 0, 64, 512));
    tall.setSize(FloatSize(64, 3400));
    compositor.composite(scene, result);
    char what[112];
    snprintf(what, sizeof(what), "nothing painted for a change or a growth far away, and %u tiles were in all", painter->paints);
    check.expectTrue(what, painter->paints == 3);
    show(0, "back at the top, changed while away", 4);
    show(3200, "down where it grew", 6);
}

// A layer three tiles tall, painted whole, with a small rect marked dirty in its top tile and another
// in its bottom one. Each gets painted where it is and the tile between them doesn't get painted at
// all, where the rect around both would take in some of all three.
void rectsFarApart(Compositor& compositor, CompositorScene& result)
{
    constexpr int bandHeight = 100;
    int shift = 0;
    compositor.paintWholeLayers(true);
    Scene scene;
    Painter* painter = nullptr;
    GraphicsLayer& tall = scene.add(scene.root(), FloatRect(0, 0, 64, 1400),
        [&shift](GraphicsContext& context, const FloatSize& size) {
            for (int top = 0; top < size.height(); top += bandHeight) {
                uint32_t color = band(top / bandHeight + shift);
                context.fillRect(FloatRect(0, top, size.width(), bandHeight), rgba(color >> 24, color >> 16, color >> 8));
            }
        },
        &painter);
    compositor.composite(scene, result);
    unsigned paints = painter->paints;
    auto pixels = painter->pixels;
    shift = 3;
    tall.setNeedsDisplayInRect(FloatRect(0, 0, 64, bandHeight));
    tall.setNeedsDisplayInRect(FloatRect(0, 1300, 64, bandHeight));
    compositor.composite(scene, result);
    Checker check(result);
    char what[112];
    snprintf(what, sizeof(what), "two tiles painted for the two rects, and %u were", painter->paints - paints);
    check.expectTrue(what, painter->paints - paints == 2);
    snprintf(what, sizeof(what), "12800 pixels painted, the two rects', and %llu were", painter->pixels - pixels);
    check.expectTrue(what, painter->pixels - pixels == 2 * 64 * bandHeight);
    check.expect("the top rect painted again", 32, 30, band(3));
    check.expect("below it left alone", 32, 150, band(1));
    tall.setPosition(FloatPoint(0, -1250));
    compositor.composite(scene, result);
    check.expect("the bottom rect painted again", 32, 60, band(16));
    check.expect("above it left alone", 32, 20, band(12));
    compositor.paintWholeLayers(false);
}

// A layer clipped to its bounds whose contents move by its bounds origin, the way a composited
// scroller's do: set once the way a script's scroll sets it and once synced the way a user's scroll
// does. The contents move, nothing shows outside the clip, and nothing gets painted again.
void boundsOrigin(Compositor& compositor, CompositorScene& result)
{
    constexpr int bandHeight = 100;
    Scene scene;
    GraphicsLayer& container = scene.add(scene.root(), FloatRect(64, 64, 128, 128));
    container.setMasksToBounds(true);
    Painter* painter = nullptr;
    scene.add(container, FloatRect(0, 0, 128, 512),
        [](GraphicsContext& context, const FloatSize& size) {
            for (int top = 0; top < size.height(); top += bandHeight) {
                uint32_t color = band(top / bandHeight);
                context.fillRect(FloatRect(0, top, size.width(), bandHeight), rgba(color >> 24, color >> 16, color >> 8));
            }
        },
        &painter);
    CompositorScene frame;
    compositor.composite(scene, frame);
    Checker check(result);
    Checker checkFirst(frame);
    checkFirst.expect("the band at 16, before any scroll", 128, 80, band(0));
    container.setBoundsOrigin(FloatPoint(0, 200));
    compositor.composite(scene, frame);
    checkFirst.expect("the band at 216, set to 200", 128, 80, band(2));
    checkFirst.expect("the band at 316, set to 200", 128, 180, band(3));
    container.syncBoundsOrigin(FloatPoint(0, 350));
    compositor.composite(scene, result);
    check.expect("the band at 366, synced to 350", 128, 80, band(3));
    check.expect("the band at 466, synced to 350", 128, 180, band(4));
    check.expect("nothing above the clip", 128, 40, kClear);
    check.expect("nothing below the clip", 128, 220, kClear);
    check.expectTrue("painted once", painter->paints == 1);
    result.checks += frame.checks;
    result.failures.insert(result.failures.end(), frame.failures.begin(), frame.failures.end());
}

// Fifty layers at a time, half of them see-through, over thirty frames that move them: what a
// frame costs, with nothing checked.
void fiftyLayers(Compositor& compositor, CompositorScene& result)
{
    Scene scene;
    std::vector<GraphicsLayer*> layers;
    for (int index = 0; index < 50; ++index) {
        float x = (index * 37) % (kSize - 64);
        float y = (index * 53) % (kSize - 64);
        Color color = rgba((index * 71) & 0xff, (index * 131) & 0xff, (index * 29) & 0xff);
        GraphicsLayer& layer = scene.add(scene.root(), FloatRect(x, y, 64, 64), fill(color));
        if (index % 2)
            layer.setOpacity(0.5);
        layers.push_back(&layer);
    }
    double cpu = 0;
    double total = 0;
    constexpr int frames = 30;
    for (int frame = 0; frame < frames; ++frame) {
        for (size_t index = 0; index < layers.size(); ++index) {
            FloatPoint position = layers[index]->position();
            layers[index]->setPosition(FloatPoint(fmodf(position.x() + 3, kSize - 64), position.y()));
        }
        compositor.composite(scene, result);
        if (frame) {
            cpu += result.cpuMilliseconds;
            total += result.totalMilliseconds;
        }
    }
    result.cpuMilliseconds = cpu / (frames - 1);
    result.totalMilliseconds = total / (frames - 1);
}

// Everything a recording has to carry for a page: text, an image scaled up, a rounded rect, a
// gradient, a box-shadow and an inset one the way BoxPainter draws it, a clip and a transparency
// layer, on a 224 px square.
void paintEverything(GraphicsContext& context, const FloatSize& size)
{
    context.fillRect(FloatRect(FloatPoint(), size), Color::white);

    FontCascadeDescription description;
    description.setOneFamily("sans-serif"_s);
    description.setSpecifiedSize(18);
    description.setComputedSize(18);
    FontCascade font(WTFMove(description));
    font.update(nullptr);
    context.setFillColor(Color::black);
    context.drawText(font, TextRun(String("Recorded paint"_s)), FloatPoint(8, 24));

    if (auto small = ImageBuffer::create(FloatSize(4, 4), RenderingMode::Unaccelerated, RenderingPurpose::Unspecified, 1,
        DestinationColorSpace::SRGB(), ImageBufferPixelFormat::BGRA8)) {
        small->context().fillRect(FloatRect(0, 0, 2, 4), Color::red);
        small->context().fillRect(FloatRect(2, 0, 2, 4), Color::blue);
        if (auto image = ImageBuffer::sinkIntoNativeImage(WTFMove(small)))
            context.drawNativeImage(*image, FloatRect(8, 40, 64, 48), FloatRect(0, 0, 4, 4));
    }

    context.fillRoundedRect(FloatRoundedRect(FloatRect(88, 40, 56, 48), FloatRoundedRect::Radii(12)), rgba(0, 128, 0));

    auto gradient = Gradient::create(Gradient::LinearData { FloatPoint(152, 0), FloatPoint(216, 0) },
        { ColorInterpolationMethod::SRGB { }, AlphaPremultiplication::Unpremultiplied });
    gradient->addColorStop({ 0, Color::red });
    gradient->addColorStop({ 1, Color::blue });
    context.fillRect(FloatRect(152, 40, 64, 48), gradient);

    context.save();
    context.setDropShadow({ FloatSize(6, 6), 4, rgba(0, 0, 0, 160), ShadowRadiusMode::Default });
    context.fillRect(FloatRect(8, 104, 56, 40), rgba(255, 200, 0));
    context.restore();

    FloatRoundedRect hole(FloatRect(88, 104, 56, 40), FloatRoundedRect::Radii(8));
    context.save();
    context.clipRoundedRect(hole);
    context.setDropShadow({ FloatSize(4, 4), 6, rgba(0, 0, 160), ShadowRadiusMode::Default });
    context.setFillColor(rgba(0, 0, 160));
    FloatRect outside = hole.rect();
    outside.inflate(24);
    context.fillRectWithRoundedHole(outside, hole, rgba(0, 0, 160));
    context.restore();

    context.save();
    context.clip(FloatRect(160, 104, 48, 40));
    context.setFillColor(rgba(200, 0, 200));
    context.fillEllipse(FloatRect(152, 96, 80, 64));
    context.restore();

    context.beginTransparencyLayer(0.5);
    context.fillRect(FloatRect(8, 160, 64, 48), Color::red);
    context.fillRect(FloatRect(40, 176, 64, 40), Color::blue);
    context.endTransparencyLayer();
}

// The same layer painted directly and then recorded and replayed, which has to come out the same to
// the pixel. Each goes into a layer of its own with new textures, both kept until the end, since
// Cemu can go on drawing what a texture held before a write over it.
void recordedPaint(Compositor& compositor, CompositorScene& result)
{
    auto split = BitmapTexture::paintSplit();
    Scene directScene;
    directScene.add(directScene.root(), FloatRect(16, 16, 224, 224), paintEverything);
    BitmapTexture::setPaintSplit(BitmapTexture::PaintSplit::Off);
    CompositorScene direct;
    compositor.composite(directScene, direct);
    Scene scene;
    scene.add(scene.root(), FloatRect(16, 16, 224, 224), paintEverything);
    BitmapTexture::setPaintSplit(BitmapTexture::PaintSplit::Recorded);
    GraphicsLayerTextureMapper::takePaintReport();
    compositor.composite(scene, result);
    auto report = GraphicsLayerTextureMapper::takePaintReport();
    BitmapTexture::setPaintSplit(split);

    Checker check(result);
    check.expectTrue("the second paint went through a recording", report.split.paints && report.split.operations);
    check.expect("the rounded rect", 132, 80, 0x008000ff);
    check.expect("half the blue alone where the transparency layer's rects overlap", 72, 204, 0x8080ffff, 4);
    bool text = false;
    for (int y = 22; y < 42 && !text; ++y) {
        for (int x = 24; x < 136 && !text; ++x)
            text = (result.pixels[y * result.width + x] >> 24) < 128;
    }
    check.expectTrue("the text drew", text);
    unsigned different = 0;
    size_t first = 0;
    for (size_t index = 0; index < result.pixels.size() && index < direct.pixels.size(); ++index) {
        if (result.pixels[index] != direct.pixels[index] && !different++)
            first = index;
    }
    ++result.checks;
    if (different || result.pixels.size() != direct.pixels.size()) {
        char line[160];
        snprintf(line, sizeof(line), "%u pixels differ from the direct paint, first at %d,%d: direct %08x, recorded %08x", different,
            int(first % kSize), int(first / kSize), direct.pixels[first], result.pixels[first]);
        result.failures.push_back(line);
    }
    char line[160];
    snprintf(line, sizeof(line), "recorded paint: %u operations, record %.2f ms, replay %.2f ms, glyphs %.2f ms", report.split.operations,
        report.split.record.milliseconds(), report.split.replay.milliseconds(), report.split.glyphs.milliseconds());
    OSReport("%s\n", line);
}

// Frames that have to come out the same to the pixel, one painted through buffers and the result
// painted in place.
void expectSamePixels(CompositorScene& result, const CompositorScene& buffered, const char* what)
{
    unsigned different = 0;
    size_t first = 0;
    for (size_t index = 0; index < result.pixels.size() && index < buffered.pixels.size(); ++index) {
        if (result.pixels[index] != buffered.pixels[index] && !different++)
            first = index;
    }
    ++result.checks;
    if (different || result.pixels.size() != buffered.pixels.size()) {
        char line[192];
        snprintf(line, sizeof(line), "%s: %u pixels differ from the paint through a buffer, first at %d,%d: buffer %08x, in place %08x",
            what, different, int(first % kSize), int(first / kSize), buffered.pixels[first], result.pixels[first]);
        result.failures.push_back(line);
    }
}

// Bands 100 high in colors that move on with shift, with a word and a gradient across the edge
// between the first two 512 px tiles.
void paintAcrossEdge(GraphicsContext& context, const FloatSize& size, int shift)
{
    for (int top = 0; top < size.height(); top += 100) {
        uint32_t color = band(top / 100 + shift);
        context.fillRect(FloatRect(0, top, size.width(), 100), rgba(color >> 24, color >> 16, color >> 8));
    }
    auto gradient = Gradient::create(Gradient::LinearData { FloatPoint(0, 448), FloatPoint(0, 576) },
        { ColorInterpolationMethod::SRGB { }, AlphaPremultiplication::Unpremultiplied });
    uint32_t from = band(shift + 20);
    uint32_t to = band(shift + 21);
    gradient->addColorStop({ 0, rgba(from >> 24, from >> 16, from >> 8) });
    gradient->addColorStop({ 1, rgba(to >> 24, to >> 16, to >> 8) });
    context.fillRect(FloatRect(112, 448, 64, 128), gradient);

    FontCascadeDescription description;
    description.setOneFamily("sans-serif"_s);
    description.setSpecifiedSize(18);
    description.setComputedSize(18);
    FontCascade font(WTFMove(description));
    font.update(nullptr);
    context.setFillColor(Color::black);
    context.drawText(font, TextRun(String("Edge"_s)), FloatPoint(36, 520));
}

// A layer taller than the view in squares of color, with everything paintEverything draws in the
// part that shows.
void paintTall(GraphicsContext& context, const FloatSize& size)
{
    for (int y = 0; y < size.height(); y += 32) {
        for (int x = 0; x < size.width(); x += 32)
            context.fillRect(FloatRect(x, y, 32, 32), rgba(uint8_t(x), uint8_t(y), uint8_t(x ^ y)));
    }
    context.translate(0, 256);
    paintEverything(context, FloatSize(224, 224));
}

// The same layer painted by the engine thread alone and then with both paint workers and VERIFY
// on, at a contents scale, which has to come out the same to the pixel with pieces run on the
// workers and none that VERIFY finds wrong. Its first tile is two pieces, the second one more. Each
// goes into a layer of its own with new textures, both kept until the end.
void threadedPaintAt(Compositor& compositor, CompositorScene& result, float scale, Scene& directScene, Scene& scene)
{
    auto mode = PaintWorkers::mode();
    bool verify = PaintWorkers::verify();
    PaintWorkers::start();
    Painter* painter = nullptr;
    directScene.add(directScene.root(), FloatRect(0, -256, 256, 768), paintTall, &painter);
    painter->scale = scale;
    PaintWorkers::setMode(PaintWorkers::Mode::Off);
    CompositorScene direct;
    compositor.composite(directScene, direct);
    scene.add(scene.root(), FloatRect(0, -256, 256, 768), paintTall, &painter);
    painter->scale = scale;
    PaintWorkers::setMode(PaintWorkers::Mode::Two);
    PaintWorkers::setVerify(true);
    PaintWorkers::takeLine();
    unsigned before = PaintWorkers::piecesOnWorkers();
    compositor.composite(scene, result);
    unsigned onWorkers = PaintWorkers::piecesOnWorkers() - before;
    auto line = PaintWorkers::takeLine();
    PaintWorkers::setMode(mode);
    PaintWorkers::setVerify(verify);

    Checker check(result);
    char what[192];
    snprintf(what, sizeof(what), "at scale %.0f the second paint ran pieces on the workers, and %u did", scale, onWorkers);
    check.expectTrue(what, onWorkers > 0);
    unsigned verified = 0;
    unsigned verifiedOnWorkers = 0;
    unsigned replayDiffers = 0;
    unsigned directDiffers = 0;
    auto at = line.find("; verify ");
    bool read = at != std::string::npos && sscanf(line.c_str() + at, "; verify %u pieces, %u on workers, %u differ from their replay, %u from a direct paint",
        &verified, &verifiedOnWorkers, &replayDiffers, &directDiffers) == 4;
    snprintf(what, sizeof(what), "at scale %.0f VERIFY checked %u pieces, %u of them from the workers, %u differ from their replay and %u from a direct paint",
        scale, verified, verifiedOnWorkers, replayDiffers, directDiffers);
    check.expectTrue(what, read && verifiedOnWorkers && !replayDiffers && !directDiffers);
    unsigned different = 0;
    size_t first = 0;
    for (size_t index = 0; index < result.pixels.size() && index < direct.pixels.size(); ++index) {
        if (result.pixels[index] != direct.pixels[index] && !different++)
            first = index;
    }
    ++result.checks;
    if (different || result.pixels.size() != direct.pixels.size()) {
        snprintf(what, sizeof(what), "at scale %.0f %u pixels differ from the engine thread's paint, first at %d,%d: engine %08x, workers %08x", scale,
            different, int(first % kSize), int(first / kSize), direct.pixels[first], result.pixels[first]);
        result.failures.push_back(what);
    }
}

// The layer at a contents scale of 1 and then of 2, the way a zoomed page paints.
void threadedPaint(Compositor& compositor, CompositorScene& result)
{
    Scene scenes[4];
    CompositorScene scaled;
    threadedPaintAt(compositor, result, 1, scenes[0], scenes[1]);
    threadedPaintAt(compositor, scaled, 2, scenes[2], scenes[3]);
    result.checks += scaled.checks;
    result.failures.insert(result.failures.end(), scaled.failures.begin(), scaled.failures.end());
}

// Everything a page paints and a rect across the edge between two tiles painted again, once through
// buffers and once in place, which have to come out the same to the pixel. Each way gets layers of
// its own, all kept until the end. Cemu can go on drawing what a texture held before a write over
// it, so the rect painted again only compares on the console.
void paintedInPlace(Compositor& compositor, CompositorScene& result)
{
    bool inPlace = BitmapTexture::paintInPlace();
    CompositorScene bufferedWhole;
    CompositorScene bufferedEdge;
    CompositorScene placedWhole;
    unsigned uploads[2] { };
    Scene scenes[2];
    Scene tallScenes[2];
    int shift = 0;
    GraphicsLayer* talls[2];
    for (int placed = 0; placed < 2; ++placed) {
        BitmapTexture::setPaintInPlace(placed);
        auto before = WebCore::GLESWiiU::counts().inPlaceUploads;
        scenes[placed].add(scenes[placed].root(), FloatRect(16, 16, 224, 224), paintEverything);
        compositor.composite(scenes[placed], placed ? placedWhole : bufferedWhole);
        // The edge between the layer's first two tiles is at 128 in the view.
        shift = 0;
        talls[placed] = &tallScenes[placed].add(tallScenes[placed].root(), FloatRect(0, -384, 256, 1024),
            [&shift](GraphicsContext& context, const FloatSize& size) { paintAcrossEdge(context, size, shift); });
        CompositorScene first;
        compositor.composite(tallScenes[placed], first);
        shift = 5;
        talls[placed]->setNeedsDisplayInRect(FloatRect(32, 480, 128, 64));
        compositor.composite(tallScenes[placed], placed ? result : bufferedEdge);
        uploads[placed] = WebCore::GLESWiiU::counts().inPlaceUploads - before;
    }
    BitmapTexture::setPaintInPlace(inPlace);

    Checker check(result);
    char what[112];
    snprintf(what, sizeof(what), "nothing painted in place through buffers, and %u tiles were", uploads[0]);
    check.expectTrue(what, !uploads[0]);
    snprintf(what, sizeof(what), "five tiles painted in place, the layer's, the tall one's two twice, and %u were", uploads[1]);
    check.expectTrue(what, uploads[1] == 5);
    expectSamePixels(placedWhole, bufferedWhole, "text, an image, a rounded rect, a gradient");
    result.checks += placedWhole.checks;
    result.failures.insert(result.failures.end(), placedWhole.failures.begin(), placedWhole.failures.end());
    expectSamePixels(result, bufferedEdge, "a rect across a tile edge painted again");
    check.expect("in the rect, above the edge, painted again", 90, 110, band(4 + 5));
    check.expect("in the rect, below the edge, painted again", 90, 150, band(5 + 5));
    check.expect("left of the rect, left alone", 16, 110, band(4));
    check.expect("below the rect, left alone", 90, 170, band(5));
}

// A layer several views tall, with tiles in the view and near it, and the tiles near it left for
// later updates. The ones in the view get painted first, then one near it even with no time left,
// the others near it wait until an update has time, and what changed in a tile while it waited
// shows once it's in the view. With the view first off, every tile near the view gets painted and
// only the ones that meet the view count as in it. The frames
// after the first draw tiles painted into textures they had already, so on Cemu only the paint
// counts hold.
void visibleTilesFirst(Compositor& compositor, CompositorScene& result)
{
    constexpr int bandHeight = 100;
    bool visibleFirst = GraphicsLayerTextureMapper::paintVisibleFirst();
    int shift = 0;
    Scene scene;
    Painter* painter = nullptr;
    GraphicsLayer& tall = scene.add(scene.root(), FloatRect(0, -600, 64, 3000),
        [&shift](GraphicsContext& context, const FloatSize& size) {
            for (int top = 0; top < size.height(); top += bandHeight) {
                uint32_t color = band(top / bandHeight + shift);
                context.fillRect(FloatRect(0, top, size.width(), bandHeight), rgba(color >> 24, color >> 16, color >> 8));
            }
        },
        &painter);
    Checker check(result);
    auto update = [&](const char* where, Seconds budget, unsigned paints, unsigned inView, unsigned nearView, unsigned waiting, bool first = true) {
        GraphicsLayerTextureMapper::setPaintVisibleFirst(first, budget);
        GraphicsLayerTextureMapper::takePaintReport();
        compositor.composite(scene, result);
        auto tiles = GraphicsLayerTextureMapper::takePaintReport().tiles;
        char what[160];
        snprintf(what, sizeof(what), "%s: %u tiles painted in all, %u in view, %u near, %u waiting, and it was %u, %u, %u, %u", where, paints,
            inView, nearView, waiting, painter->paints, tiles.inView, tiles.nearView, tiles.waiting);
        check.expectTrue(what, painter->paints == paints && tiles.inView == inView && tiles.nearView == nearView && tiles.waiting == waiting);
    };
    // At 600 the view is on the second tile, and the first and third are near it. With no time
    // left the first gets painted anyway and the third waits.
    update("no time for the tiles near the view", 0_s, 2, 1, 1, 1);
    check.expect("the band at 620", 32, 20, band(6));
    update("time for them", 1_s, 3, 0, 1, 0);
    shift = 7;
    tall.setNeedsDisplay();
    update("all of it changed, no time for the tiles near the view", 0_s, 5, 1, 1, 1);
    check.expect("the band at 620, changed", 32, 20, band(6 + 7));
    // A tile down, the third tile is in the view with what changed while it waited, the first is
    // far away, the second painted already and the fourth near, painted with no time left.
    tall.setPosition(FloatPoint(0, -1100));
    update("moved down a tile", 0_s, 7, 1, 1, 0);
    check.expect("the band at 1120, changed while it waited", 32, 20, band(11 + 7));
    check.expect("the band at 1300, changed while it waited", 32, 200, band(13 + 7));
    shift = 9;
    tall.setNeedsDisplay();
    update("view first off, all of it changed", 0_s, 10, 1, 2, 0, false);
    check.expect("the band at 1120, view first off", 32, 20, band(11 + 9));
    GraphicsLayerTextureMapper::setPaintVisibleFirst(visibleFirst, 30_ms);
}

} // namespace

void runCompositorChecks(const std::function<void(const CompositorScene&)>& done)
{
    Compositor compositor;
    struct Entry {
        const char* name;
        void (*run)(Compositor&, CompositorScene&);
    };
    static const Entry entries[] = {
        { "placement", placement },
        { "opacity", opacity },
        { "rotation", rotation },
        { "clipping", clipping },
        { "group", group },
        { "filters", filters },
        { "move without painting", moveWithoutPainting },
        { "video hole", videoHole },
        { "faded video hole", fadedVideoHole },
        { "video hole in a group", videoHoleInGroup },
        { "video hole in a scrolled parent", videoHoleScrolled },
        { "video hole in a moved group", videoHoleInMovedGroup },
        { "bounds origin", boundsOrigin },
        { "fifty layers", fiftyLayers },
        { "growing layer", growingLayer },
        { "layer near the view", layerNearView },
        { "rects far apart", rectsFarApart },
        { "recorded paint", recordedPaint },
        { "threaded paint", threadedPaint },
        { "painted in place", paintedInPlace },
        { "visible tiles first", visibleTilesFirst },
        { "composited page", compositedPage },
        { "scrolled page", scrolledPage },
    };
    for (auto& entry : entries) {
        CompositorScene result;
        result.name = entry.name;
        auto before = WebCore::GLESWiiU::counts();
        entry.run(compositor, result);
        auto after = WebCore::GLESWiiU::counts();
        Checker check(result);
        check.expectTrue("every program came from the shader cache", after.cacheMisses == before.cacheMisses);
        check.expectTrue("no draw left out", after.skippedDraws == before.skippedDraws);
        done(result);
    }
}

} // namespace Biscotti
