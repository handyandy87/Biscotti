// Biscotti2D: 2D drawing for a native app with no GL. A Canvas draws with cairo on the CPU into
// premultiplied 32-bit ARGB pixels in the CPU's byte order, usually a Biscotti::Layer's (BiscottiScreen.h),
// and keeps the region it changed, so only those rows go to the GPU. Shapes, PNG images and text in
// the console's own font or a TTF.
//
// Colors are 0xRRGGBBAA with straight alpha. Coordinates are the canvas's pixels, from its top left,
// and a whole-number edge lands on a pixel's edge, so a filled box at whole numbers is sharp. Lines
// and strokes are centered on their path.
//
// A canvas, its images and fonts belong to one thread at a time.
//
// Provisional.

#pragma once

#include "Draw2DRegion.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Biscotti {

// 0xRRGGBBAA, straight alpha. Provisional.
using Color = uint32_t;

// A decoded picture, premultiplied. Provisional.
class Image {
public:
    // A PNG from a file or from bytes the call copies what it needs from. nullptr when it can't be
    // read or decoded. Provisional.
    static std::unique_ptr<Image> fromFile(const std::string& path);
    static std::unique_ptr<Image> fromMemory(const void* data, size_t size);
    ~Image();

    // Provisional.
    int width() const;
    int height() const;

    // Made by the calls above, since State is Biscotti2D's own.
    struct State;
    explicit Image(std::unique_ptr<State>);

private:
    std::unique_ptr<State> m_state;
    friend class Canvas;
};

// A typeface to draw text in, at any size. Provisional.
class Font {
public:
    // The console's own font, the system's shared CafeStd, which every app can read and nothing has
    // to ship. nullptr where there's none, like on the Mac. Provisional.
    static std::shared_ptr<Font> system();
    // A TrueType or OpenType file, from the app's content folder for example, or its bytes, which get
    // copied. nullptr when FreeType can't read it. Provisional.
    static std::shared_ptr<Font> fromFile(const std::string& path);
    static std::shared_ptr<Font> fromMemory(const void* data, size_t size);
    ~Font();

    // Made by the calls above, since State is Biscotti2D's own.
    struct State;
    explicit Font(std::unique_ptr<State>);

private:
    std::unique_ptr<State> m_state;
    friend class Canvas;
};

// How much room a line of text takes at a size: width is how far the pen moves, height is the
// font's ascent plus descent, and ascent is how far the baseline sits below the top. Provisional.
struct TextSize {
    float width { 0 };
    float height { 0 };
    float ascent { 0 };
};

class Canvas {
public:
    // Draws into pixels, which stay the caller's: width by height, stride bytes a row, a multiple
    // of 4. Provisional.
    Canvas(uint32_t* pixels, int width, int height, int stride);
    ~Canvas();

    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;

    // False when cairo couldn't take the pixels, and then every call does nothing. Provisional.
    bool ok() const;
    int width() const;
    int height() const;

    // Sets everything inside the clip to color, alpha and all, in place of what's there.
    // Provisional.
    void clear(Color color = 0);

    // Shapes, drawn over what's there. Provisional.
    void fillRect(float x, float y, float width, float height, Color);
    void strokeRect(float x, float y, float width, float height, float lineWidth, Color);
    void fillRoundRect(float x, float y, float width, float height, float radius, Color);
    void strokeRoundRect(float x, float y, float width, float height, float radius, float lineWidth, Color);
    void line(float x0, float y0, float x1, float y1, float lineWidth, Color);

    // An image with its top left at x, y at its own size, or scaled to width by height, with
    // opacity from 0 to 1. Provisional.
    void image(const Image&, float x, float y, float opacity = 1);
    void image(const Image&, float x, float y, float width, float height, float opacity = 1);

    // A line of UTF-8 text with its top at y, size pixels high (the font's em), and what it measures.
    // A byte that isn't well-formed UTF-8 draws as U+FFFD. Provisional.
    void text(const Font&, const std::string& utf8, float x, float y, float size, Color);
    TextSize measure(const Font&, const std::string& utf8, float size);

    // Cuts everything drawn after it to box, inside the clip before it, until pop. Provisional.
    void pushClip(const Box&);
    void popClip();
    Box clip() const;

    // What changed since the last take, cut to the canvas and the clips it was drawn under. A box
    // that runs out of the canvas only counts the part inside it. Provisional.
    const DirtyRegion& dirty() const;
    void markDirty(const Box&);
    std::vector<RowSpan> takeDirtyRows();

    // Writes the pixels to a PNG file, for a screenshot or a test. False when it can't.
    // Provisional.
    bool savePng(const std::string& path) const;

    struct State;

private:
    void changed(double x0, double y0, double x1, double y1);
    std::unique_ptr<State> m_state;
};

// Bytes as code points, with U+FFFD for anything that isn't well-formed UTF-8, the way text() draws
// them. Provisional.
std::string wellFormedUtf8(const std::string&);

} // namespace Biscotti
