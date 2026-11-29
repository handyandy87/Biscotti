#include "Biscotti2D.h"

#include "CardFile.h"
#include "PngFile.h"

#include <cairo-ft.h>
#include <cairo.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <ft2build.h>
#include FT_FREETYPE_H

#ifdef __WIIU__
#include <coreinit/memory.h>
#endif

namespace Biscotti {

namespace {

constexpr double kPi = 3.14159265358979323846;

void setColor(cairo_t* cr, Color color)
{
    cairo_set_source_rgba(cr, ((color >> 24) & 0xff) / 255.0, ((color >> 16) & 0xff) / 255.0, ((color >> 8) & 0xff) / 255.0, (color & 0xff) / 255.0);
}

void roundRectPath(cairo_t* cr, double x, double y, double width, double height, double radius)
{
    radius = std::max(0.0, std::min(radius, std::min(width, height) / 2));
    if (!radius) {
        cairo_rectangle(cr, x, y, width, height);
        return;
    }
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + width - radius, y + radius, radius, -kPi / 2, 0);
    cairo_arc(cr, x + width - radius, y + height - radius, radius, 0, kPi / 2);
    cairo_arc(cr, x + radius, y + height - radius, radius, kPi / 2, kPi);
    cairo_arc(cr, x + radius, y + radius, radius, kPi, 3 * kPi / 2);
    cairo_close_path(cr);
}

// One FreeType library for every font, made on first use and kept. FreeType doesn't lock it, so
// making and freeing faces on it goes through libraryLock.
FT_Library library()
{
    static FT_Library shared = [] {
        FT_Library made = nullptr;
        if (FT_Init_FreeType(&made))
            made = nullptr;
        return made;
    }();
    return shared;
}

std::mutex libraryLock;

cairo_user_data_key_t faceKey;

struct FaceHolder {
    FT_Face face { nullptr };
    std::vector<uint8_t> bytes;
};

void releaseFace(void* data)
{
    auto* holder = static_cast<FaceHolder*>(data);
    {
        std::lock_guard<std::mutex> hold(libraryLock);
        FT_Done_Face(holder->face);
    }
    delete holder;
}

struct PngReader {
    const uint8_t* data;
    size_t size;
    size_t at;
};

cairo_status_t readPng(void* closure, unsigned char* out, unsigned int length)
{
    auto* reader = static_cast<PngReader*>(closure);
    if (reader->size - reader->at < length)
        return CAIRO_STATUS_READ_ERROR;
    memcpy(out, reader->data + reader->at, length);
    reader->at += length;
    return CAIRO_STATUS_SUCCESS;
}

// The length of the well formed sequence at text[i], 0 where there isn't one.
size_t utf8Length(const std::string& text, size_t i)
{
    unsigned char lead = static_cast<unsigned char>(text[i]);
    size_t length = lead < 0x80 ? 1 : (lead >= 0xc2 && lead < 0xe0) ? 2 : (lead >= 0xe0 && lead < 0xf0) ? 3 : (lead >= 0xf0 && lead < 0xf5) ? 4 : 0;
    bool good = length && i + length <= text.size();
    for (size_t k = 1; good && k < length; ++k)
        good = (static_cast<unsigned char>(text[i + k]) & 0xc0) == 0x80;
    if (good && length == 3) {
        unsigned char second = static_cast<unsigned char>(text[i + 1]);
        // Overlong forms and surrogates.
        good = !(lead == 0xe0 && second < 0xa0) && !(lead == 0xed && second >= 0xa0);
    }
    if (good && length == 4) {
        unsigned char second = static_cast<unsigned char>(text[i + 1]);
        good = !(lead == 0xf0 && second < 0x90) && !(lead == 0xf4 && second >= 0x90);
    }
    return good ? length : 0;
}

bool isWellFormedUtf8(const std::string& text)
{
    for (size_t i = 0; i < text.size();) {
        size_t length = utf8Length(text, i);
        if (!length)
            return false;
        i += length;
    }
    return true;
}

// One run of glyphs for text at the origin, shaped once for the extents and the drawing. The
// buffer on the stack takes the usual label; longer runs get cairo's own.
class Shaped {
public:
    Shaped(cairo_t* cr, const std::string& utf8)
    {
        cairo_scaled_font_t* font = cairo_get_scaled_font(cr);
        m_glyphs = m_stack;
        m_count = kStack;
        std::string repaired;
        const std::string* text = &utf8;
        if (!isWellFormedUtf8(utf8)) {
            repaired = wellFormedUtf8(utf8);
            text = &repaired;
        }
        if (cairo_scaled_font_text_to_glyphs(font, 0, 0, text->c_str(), static_cast<int>(text->size()), &m_glyphs, &m_count, nullptr, nullptr, nullptr) != CAIRO_STATUS_SUCCESS) {
            m_glyphs = m_stack;
            m_count = 0;
        }
        cairo_scaled_font_glyph_extents(font, m_glyphs, m_count, &m_extents);
    }
    ~Shaped()
    {
        if (m_glyphs != m_stack)
            cairo_glyph_free(m_glyphs);
    }
    Shaped(const Shaped&) = delete;
    Shaped& operator=(const Shaped&) = delete;

    const cairo_text_extents_t& extents() const { return m_extents; }
    void show(cairo_t* cr, double x, double y)
    {
        for (int i = 0; i < m_count; ++i) {
            m_glyphs[i].x += x;
            m_glyphs[i].y += y;
        }
        cairo_show_glyphs(cr, m_glyphs, m_count);
    }

private:
    static constexpr int kStack = 64;
    cairo_glyph_t m_stack[kStack];
    cairo_glyph_t* m_glyphs;
    int m_count;
    cairo_text_extents_t m_extents;
};

} // namespace

std::string wellFormedUtf8(const std::string& text)
{
    static const char kReplacement[] = "\xef\xbf\xbd";
    std::string out;
    size_t i = 0;
    while (i < text.size()) {
        size_t length = utf8Length(text, i);
        if (length) {
            out.append(text, i, length);
            i += length;
        } else {
            out += kReplacement;
            ++i;
        }
    }
    return out;
}

struct Image::State {
    cairo_surface_t* surface { nullptr };
};

Image::Image(std::unique_ptr<State> state)
    : m_state(std::move(state))
{
}

Image::~Image()
{
    cairo_surface_destroy(m_state->surface);
}

static std::unique_ptr<Image::State> imageState(cairo_surface_t* surface)
{
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS || cairo_image_surface_get_width(surface) <= 0
        || cairo_image_surface_get_height(surface) <= 0) {
        cairo_surface_destroy(surface);
        return nullptr;
    }
    auto state = std::make_unique<Image::State>();
    state->surface = surface;
    return state;
}

std::unique_ptr<Image> Image::fromFile(const std::string& path)
{
    auto state = imageState(Present::pngSurfaceFromFile(path));
    return state ? std::unique_ptr<Image>(new Image(std::move(state))) : nullptr;
}

std::unique_ptr<Image> Image::fromMemory(const void* data, size_t size)
{
    if (!data || !size)
        return nullptr;
    PngReader reader { static_cast<const uint8_t*>(data), size, 0 };
    auto state = imageState(cairo_image_surface_create_from_png_stream(readPng, &reader));
    return state ? std::unique_ptr<Image>(new Image(std::move(state))) : nullptr;
}

int Image::width() const
{
    return cairo_image_surface_get_width(m_state->surface);
}

int Image::height() const
{
    return cairo_image_surface_get_height(m_state->surface);
}

struct Font::State {
    cairo_font_face_t* face { nullptr };
};

Font::Font(std::unique_ptr<State> state)
    : m_state(std::move(state))
{
}

Font::~Font()
{
    cairo_font_face_destroy(m_state->face);
}

// A font over bytes, which the holder keeps when it owns them. The cairo face frees the FreeType face
// once nothing, a scaled font in cairo's cache included, holds it.
static std::shared_ptr<Font> fontFrom(const uint8_t* data, size_t size, std::vector<uint8_t> owned)
{
    FT_Library shared = library();
    if (!shared || !size)
        return nullptr;
    auto* holder = new FaceHolder;
    holder->bytes = std::move(owned);
    if (!holder->bytes.empty())
        data = holder->bytes.data();
    FT_Error made;
    {
        std::lock_guard<std::mutex> hold(libraryLock);
        made = FT_New_Memory_Face(shared, data, static_cast<FT_Long>(size), 0, &holder->face);
    }
    if (made) {
        delete holder;
        return nullptr;
    }
    cairo_font_face_t* face = cairo_ft_font_face_create_for_ft_face(holder->face, 0);
    if (cairo_font_face_status(face) != CAIRO_STATUS_SUCCESS
        || cairo_font_face_set_user_data(face, &faceKey, holder, releaseFace) != CAIRO_STATUS_SUCCESS) {
        cairo_font_face_destroy(face);
        releaseFace(holder);
        return nullptr;
    }
    auto state = std::make_unique<Font::State>();
    state->face = face;
    return std::make_shared<Font>(std::move(state));
}

std::shared_ptr<Font> Font::system()
{
#ifdef __WIIU__
    void* data = nullptr;
    uint32_t size = 0;
    if (OSGetSharedData(OS_SHAREDDATATYPE_FONT_STANDARD, 0, &data, &size) && data && size)
        return fontFrom(static_cast<const uint8_t*>(data), size, { });
#endif
    return nullptr;
}

std::shared_ptr<Font> Font::fromFile(const std::string& path)
{
    std::vector<uint8_t> bytes;
    if (!Present::readFile(path, bytes, SIZE_MAX))
        return nullptr;
    size_t size = bytes.size();
    return fontFrom(nullptr, size, std::move(bytes));
}

std::shared_ptr<Font> Font::fromMemory(const void* data, size_t size)
{
    if (!data || !size)
        return nullptr;
    const auto* bytes = static_cast<const uint8_t*>(data);
    return fontFrom(nullptr, size, std::vector<uint8_t>(bytes, bytes + size));
}

struct Canvas::State {
    State(int width, int height)
        : dirty(width, height)
        , clips(width, height)
    {
    }

    cairo_surface_t* surface { nullptr };
    cairo_t* cr { nullptr };
    int width { 0 };
    int height { 0 };
    DirtyRegion dirty;
    ClipStack clips;
};

Canvas::Canvas(uint32_t* pixels, int width, int height, int stride)
    : m_state(std::make_unique<State>(width, height))
{
    auto& state = *m_state;
    state.width = width;
    state.height = height;
    if (!pixels || width <= 0 || height <= 0 || stride < width * 4 || stride % 4)
        return;
    state.surface = cairo_image_surface_create_for_data(reinterpret_cast<unsigned char*>(pixels), CAIRO_FORMAT_ARGB32, width, height, stride);
    if (cairo_surface_status(state.surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(state.surface);
        state.surface = nullptr;
        return;
    }
    // cairo hands back an error context, not null, when it runs out of memory.
    state.cr = cairo_create(state.surface);
    if (cairo_status(state.cr) != CAIRO_STATUS_SUCCESS) {
        cairo_destroy(state.cr);
        state.cr = nullptr;
        return;
    }
    cairo_font_options_t* options = cairo_font_options_create();
    cairo_font_options_set_antialias(options, CAIRO_ANTIALIAS_GRAY);
    cairo_font_options_set_hint_style(options, CAIRO_HINT_STYLE_SLIGHT);
    cairo_font_options_set_hint_metrics(options, CAIRO_HINT_METRICS_ON);
    cairo_set_font_options(state.cr, options);
    cairo_font_options_destroy(options);
}

Canvas::~Canvas()
{
    if (m_state->cr)
        cairo_destroy(m_state->cr);
    if (m_state->surface)
        cairo_surface_destroy(m_state->surface);
}

bool Canvas::ok() const
{
    return m_state->cr && cairo_status(m_state->cr) == CAIRO_STATUS_SUCCESS;
}

int Canvas::width() const
{
    return m_state->width;
}

int Canvas::height() const
{
    return m_state->height;
}

// The pixels from x0, y0 to x1, y1 changed, as far as the clip lets them.
void Canvas::changed(double x0, double y0, double x1, double y1)
{
    int left = static_cast<int>(std::floor(x0));
    int top = static_cast<int>(std::floor(y0));
    int right = static_cast<int>(std::ceil(x1));
    int bottom = static_cast<int>(std::ceil(y1));
    m_state->dirty.add(intersect(Box { left, top, right - left, bottom - top }, m_state->clips.current()));
}

void Canvas::clear(Color color)
{
    cairo_t* cr = m_state->cr;
    if (!cr)
        return;
    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    setColor(cr, color);
    cairo_paint(cr);
    cairo_restore(cr);
    m_state->dirty.add(m_state->clips.current());
}

void Canvas::fillRect(float x, float y, float width, float height, Color color)
{
    fillRoundRect(x, y, width, height, 0, color);
}

void Canvas::strokeRect(float x, float y, float width, float height, float lineWidth, Color color)
{
    strokeRoundRect(x, y, width, height, 0, lineWidth, color);
}

void Canvas::fillRoundRect(float x, float y, float width, float height, float radius, Color color)
{
    cairo_t* cr = m_state->cr;
    if (!cr || width <= 0 || height <= 0)
        return;
    roundRectPath(cr, x, y, width, height, radius);
    setColor(cr, color);
    double x0, y0, x1, y1;
    cairo_fill_extents(cr, &x0, &y0, &x1, &y1);
    cairo_fill(cr);
    changed(x0, y0, x1, y1);
}

void Canvas::strokeRoundRect(float x, float y, float width, float height, float radius, float lineWidth, Color color)
{
    cairo_t* cr = m_state->cr;
    if (!cr || width <= 0 || height <= 0 || lineWidth <= 0)
        return;
    roundRectPath(cr, x, y, width, height, radius);
    setColor(cr, color);
    cairo_set_line_width(cr, lineWidth);
    double x0, y0, x1, y1;
    cairo_stroke_extents(cr, &x0, &y0, &x1, &y1);
    cairo_stroke(cr);
    changed(x0, y0, x1, y1);
}

void Canvas::line(float x0, float y0, float x1, float y1, float lineWidth, Color color)
{
    cairo_t* cr = m_state->cr;
    if (!cr || lineWidth <= 0)
        return;
    cairo_move_to(cr, x0, y0);
    cairo_line_to(cr, x1, y1);
    setColor(cr, color);
    cairo_set_line_width(cr, lineWidth);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
    double left, top, right, bottom;
    cairo_stroke_extents(cr, &left, &top, &right, &bottom);
    cairo_stroke(cr);
    // Antialiasing can reach a pixel past the stroke's own box.
    changed(left - 1, top - 1, right + 1, bottom + 1);
}

void Canvas::image(const Image& picture, float x, float y, float opacity)
{
    image(picture, x, y, picture.width(), picture.height(), opacity);
}

void Canvas::image(const Image& picture, float x, float y, float width, float height, float opacity)
{
    cairo_t* cr = m_state->cr;
    if (!cr || width <= 0 || height <= 0 || opacity <= 0)
        return;
    cairo_save(cr);
    cairo_rectangle(cr, x, y, width, height);
    cairo_clip(cr);
    cairo_translate(cr, x, y);
    cairo_scale(cr, width / picture.width(), height / picture.height());
    cairo_set_source_surface(cr, picture.m_state->surface, 0, 0);
    bool scaled = width != picture.width() || height != picture.height();
    cairo_pattern_set_filter(cairo_get_source(cr), scaled ? CAIRO_FILTER_GOOD : CAIRO_FILTER_NEAREST);
    cairo_paint_with_alpha(cr, std::min(opacity, 1.0f));
    cairo_restore(cr);
    changed(x, y, x + width, y + height);
}

void Canvas::text(const Font& font, const std::string& utf8, float x, float y, float size, Color color)
{
    cairo_t* cr = m_state->cr;
    if (!cr || utf8.empty() || size <= 0)
        return;
    cairo_set_font_face(cr, font.m_state->face);
    cairo_set_font_size(cr, size);
    cairo_font_extents_t fontExtents;
    cairo_font_extents(cr, &fontExtents);
    Shaped shaped(cr, utf8);
    const cairo_text_extents_t& extents = shaped.extents();
    double baseline = y + fontExtents.ascent;
    setColor(cr, color);
    shaped.show(cr, x, baseline);
    cairo_new_path(cr);
    // Antialiasing and hinting can reach a pixel past the ink's box.
    changed(x + extents.x_bearing - 1, baseline + extents.y_bearing - 1, x + extents.x_bearing + extents.width + 1,
        baseline + extents.y_bearing + extents.height + 1);
}

TextSize Canvas::measure(const Font& font, const std::string& utf8, float size)
{
    cairo_t* cr = m_state->cr;
    if (!cr || size <= 0)
        return { };
    cairo_set_font_face(cr, font.m_state->face);
    cairo_set_font_size(cr, size);
    cairo_font_extents_t fontExtents;
    cairo_font_extents(cr, &fontExtents);
    Shaped shaped(cr, utf8);
    const cairo_text_extents_t& extents = shaped.extents();
    return { static_cast<float>(extents.x_advance), static_cast<float>(fontExtents.ascent + fontExtents.descent),
        static_cast<float>(fontExtents.ascent) };
}

void Canvas::pushClip(const Box& box)
{
    auto& state = *m_state;
    state.clips.push(box);
    if (!state.cr)
        return;
    cairo_save(state.cr);
    const Box& clip = state.clips.current();
    cairo_new_path(state.cr);
    cairo_rectangle(state.cr, clip.x, clip.y, std::max(clip.width, 0), std::max(clip.height, 0));
    cairo_clip(state.cr);
}

void Canvas::popClip()
{
    auto& state = *m_state;
    if (state.clips.pop() && state.cr)
        cairo_restore(state.cr);
}

Box Canvas::clip() const
{
    return m_state->clips.current();
}

const DirtyRegion& Canvas::dirty() const
{
    return m_state->dirty;
}

void Canvas::markDirty(const Box& box)
{
    m_state->dirty.add(box);
}

std::vector<RowSpan> Canvas::takeDirtyRows()
{
    auto rows = m_state->dirty.rows();
    m_state->dirty.clear();
    if (m_state->surface)
        cairo_surface_flush(m_state->surface);
    return rows;
}

bool Canvas::savePng(const std::string& path) const
{
    if (!m_state->surface)
        return false;
    cairo_surface_flush(m_state->surface);
    return cairo_surface_write_to_png(m_state->surface, path.c_str()) == CAIRO_STATUS_SUCCESS;
}

} // namespace Biscotti
