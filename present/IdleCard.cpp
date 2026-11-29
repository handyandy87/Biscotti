#include "IdleCard.h"

#include "PngFile.h"
#include "TextMeasure.h"

#include <algorithm>
#include <string>

namespace Present {

namespace {

const char* const kEllipsis = "...";

void setFont(cairo_t* cr, double size, bool bold)
{
    cairo_select_font_face(cr, "sans-serif", CAIRO_FONT_SLANT_NORMAL, bold ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, size);
}

// The text as one string per code point. A byte that doesn't start or finish a well-formed sequence
// is U+FFFD, which keeps invalid UTF-8 from putting the cairo context into an error state.
std::vector<std::string> codePoints(const std::string& text)
{
    static const char kReplacement[] = "\xef\xbf\xbd";
    std::vector<std::string> points;
    size_t i = 0;
    while (i < text.size()) {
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
        if (!good) {
            points.push_back(kReplacement);
            ++i;
            continue;
        }
        points.push_back(text.substr(i, length));
        i += length;
    }
    return points;
}

std::string joined(const std::vector<std::string>& points, size_t count)
{
    std::string text;
    for (size_t i = 0; i < count && i < points.size(); ++i)
        text += points[i];
    return text;
}

double textWidth(cairo_t* cr, const std::string& text)
{
    return TextMeasure::advance(cr, text);
}

// The picture scaled to cover size x size, centered, and cut to that square.
void paintCover(cairo_t* cr, cairo_surface_t* picture, double x, double y, double size)
{
    int pw = cairo_image_surface_get_width(picture);
    int ph = cairo_image_surface_get_height(picture);
    if (pw <= 0 || ph <= 0)
        return;
    double scale = size / std::min(pw, ph);
    cairo_save(cr);
    cairo_rectangle(cr, x, y, size, size);
    cairo_clip(cr);
    cairo_translate(cr, x + (size - pw * scale) / 2, y + (size - ph * scale) / 2);
    cairo_scale(cr, scale, scale);
    cairo_set_source_surface(cr, picture, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BEST);
    cairo_paint(cr);
    cairo_restore(cr);
}

bool usable(cairo_surface_t* surface)
{
    return surface && cairo_surface_status(surface) == CAIRO_STATUS_SUCCESS && cairo_surface_get_type(surface) == CAIRO_SURFACE_TYPE_IMAGE
        && cairo_image_surface_get_width(surface) > 0 && cairo_image_surface_get_height(surface) > 0;
}

struct ReadState {
    const uint8_t* data;
    size_t size;
    size_t at;
};

cairo_status_t readBytes(void* closure, unsigned char* out, unsigned int length)
{
    auto* state = static_cast<ReadState*>(closure);
    if (state->at + length > state->size)
        return CAIRO_STATUS_READ_ERROR;
    memcpy(out, state->data + state->at, length);
    state->at += length;
    return CAIRO_STATUS_SUCCESS;
}

bool toRGBA(cairo_surface_t* source, int maxWidth, int maxHeight, std::vector<uint8_t>& rgba, int& width, int& height)
{
    if (!usable(source))
        return false;
    int sw = cairo_image_surface_get_width(source);
    int sh = cairo_image_surface_get_height(source);
    double scale = 1;
    if (maxWidth > 0 && sw > maxWidth)
        scale = std::min(scale, static_cast<double>(maxWidth) / sw);
    if (maxHeight > 0 && sh > maxHeight)
        scale = std::min(scale, static_cast<double>(maxHeight) / sh);
    if (scale >= 1) {
        rgba = idleRGBA(source, width, height);
        return !rgba.empty();
    }
    int dw = std::max(1, static_cast<int>(sw * scale));
    int dh = std::max(1, static_cast<int>(sh * scale));
    cairo_surface_t* scaled = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, dw, dh);
    cairo_t* cr = cairo_create(scaled);
    cairo_scale(cr, static_cast<double>(dw) / sw, static_cast<double>(dh) / sh);
    cairo_set_source_surface(cr, source, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BEST);
    cairo_paint(cr);
    cairo_destroy(cr);
    rgba = idleRGBA(scaled, width, height);
    cairo_surface_destroy(scaled);
    return !rgba.empty();
}

} // namespace

std::string idleEllipsize(cairo_t* cr, const std::string& text, double width)
{
    auto points = codePoints(text);
    std::string whole = joined(points, points.size());
    if (whole.empty() || textWidth(cr, whole) <= width)
        return whole;
    size_t low = 0;
    size_t high = points.size();
    // The most code points that fit with the ellipsis after them.
    while (low < high) {
        size_t middle = (low + high + 1) / 2;
        if (textWidth(cr, joined(points, middle) + kEllipsis) <= width)
            low = middle;
        else
            high = middle - 1;
    }
    return joined(points, low) + kEllipsis;
}

std::vector<std::string> idleWrap(cairo_t* cr, const std::string& text, double width, size_t maxLines)
{
    std::vector<std::string> lines;
    auto points = codePoints(text);
    size_t at = 0;
    while (at < points.size() && points[at] == " ")
        ++at;
    while (at < points.size() && lines.size() < maxLines) {
        if (lines.size() + 1 == maxLines) {
            lines.push_back(idleEllipsize(cr, joined(std::vector<std::string>(points.begin() + at, points.end()), points.size()), width));
            return lines;
        }
        // The most code points that fit, then back to the last space if the line goes on.
        size_t fit = 0;
        while (at + fit < points.size()) {
            std::string trial;
            for (size_t i = 0; i <= fit; ++i)
                trial += points[at + i];
            if (textWidth(cr, trial) > width)
                break;
            ++fit;
        }
        if (fit == 0)
            fit = 1;
        size_t take = fit;
        if (at + fit < points.size() && points[at + fit] != " ") {
            size_t space = fit;
            while (space > 0 && points[at + space - 1] != " ")
                --space;
            if (space > 0)
                take = space;
        }
        size_t end = at + take;
        std::vector<std::string> piece(points.begin() + at, points.begin() + end);
        while (!piece.empty() && piece.back() == " ")
            piece.pop_back();
        lines.push_back(joined(piece, piece.size()));
        at = end;
        while (at < points.size() && points[at] == " ")
            ++at;
    }
    return lines;
}

cairo_surface_t* drawIdlePlaceholder(cairo_surface_t* logo, int size)
{
    if (size < 1)
        return nullptr;
    cairo_surface_t* tile = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
    if (cairo_surface_status(tile) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(tile);
        return nullptr;
    }
    cairo_t* cr = cairo_create(tile);
    cairo_set_source_rgb(cr, 0.16, 0.16, 0.16);
    cairo_paint(cr);
    if (usable(logo)) {
        double side = cairo_image_surface_get_height(logo);
        double scale = size * 0.62 / side;
        cairo_save(cr);
        cairo_translate(cr, size * 0.19, size * 0.19);
        cairo_scale(cr, scale, scale);
        cairo_rectangle(cr, 0, 0, side, side);
        cairo_clip(cr);
        cairo_set_source_surface(cr, logo, 0, 0);
        cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BEST);
        cairo_paint(cr);
        cairo_restore(cr);
    }
    cairo_destroy(cr);
    return tile;
}

cairo_surface_t* drawIdleCard(const IdleCard& card, cairo_surface_t* art, cairo_surface_t* logo, int width, int height)
{
    if (width < 1 || height < 1)
        return nullptr;
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        return nullptr;
    }
    cairo_t* cr = cairo_create(surface);
    double h = height;
    bool playing = !card.title.empty();

    cairo_surface_t* placeholder = nullptr;
    if (playing && usable(art))
        paintCover(cr, art, 0, 0, h);
    else {
        placeholder = drawIdlePlaceholder(logo, height);
        if (placeholder) {
            cairo_set_source_surface(cr, placeholder, 0, 0);
            cairo_paint(cr);
        }
    }

    // The text column: from a gap past the art to the card's right edge.
    double left = h + h * 0.1;
    double room = width - left;
    struct Line {
        std::string text;
        double size;
        bool bold;
        double gray;
    };
    std::vector<Line> lines;
    if (playing) {
        lines.push_back({ card.title, h * 0.2, true, 1.0 });
        if (!card.artist.empty())
            lines.push_back({ card.artist, h * 0.15, false, 0.8 });
        if (!card.album.empty())
            lines.push_back({ card.album, h * 0.13, false, 0.62 });
    } else
        lines.push_back({ "Nothing playing", h * 0.18, true, 0.8 });

    bool showLogo = usable(logo) && height >= 40;
    double logoHeight = h * 0.2;
    double logoWidth = showLogo ? logoHeight * cairo_image_surface_get_width(logo) / cairo_image_surface_get_height(logo) : 0;
    if (logoWidth > room) {
        logoWidth = room;
        logoHeight = logoWidth * cairo_image_surface_get_height(logo) / cairo_image_surface_get_width(logo);
    }
    // Each text wraps to two lines at most. Every line takes 1.3 times its size and the logo sits
    // 0.08 of the height below the last; if all of it is taller than the card, the sizes shrink
    // together by a tenth at a time, down to half. The logo keeps its size.
    double gap = h * 0.08;
    struct Shown {
        std::string text;
        double size;
        bool bold;
        double gray;
    };
    std::vector<Shown> shown;
    double block = 0;
    for (int step = 10; step >= 5; --step) {
        double shrink = step / 10.0;
        shown.clear();
        block = 0;
        for (auto& line : lines) {
            double size = line.size * shrink;
            setFont(cr, size, line.bold);
            for (auto& part : idleWrap(cr, line.text, room, 2)) {
                shown.push_back({ part, size, line.bold, line.gray });
                block += size * 1.3;
            }
        }
        double total = block + (showLogo ? gap + logoHeight : 0);
        if (total <= h * 0.98)
            break;
    }
    if (showLogo)
        block += gap + logoHeight;
    double top = (h - block) / 2;
    if (top < 0)
        top = 0;

    for (auto& line : shown) {
        setFont(cr, line.size, line.bold);
        cairo_font_extents_t font;
        cairo_font_extents(cr, &font);
        cairo_set_source_rgb(cr, line.gray, line.gray, line.gray);
        cairo_move_to(cr, left, top + (line.size * 1.3 - (font.ascent + font.descent)) / 2 + font.ascent);
        cairo_show_text(cr, line.text.c_str());
        top += line.size * 1.3;
    }

    if (showLogo && room > 0) {
        cairo_save(cr);
        double scale = logoHeight / cairo_image_surface_get_height(logo);
        cairo_translate(cr, left, top + gap);
        cairo_scale(cr, scale, scale);
        cairo_set_source_surface(cr, logo, 0, 0);
        cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BEST);
        cairo_paint(cr);
        cairo_restore(cr);
    }

    cairo_destroy(cr);
    if (placeholder)
        cairo_surface_destroy(placeholder);
    return surface;
}

cairo_surface_t* drawIdleClock(const std::string& time, const std::string& date, int width, int height)
{
    if (width < 1 || height < 1)
        return nullptr;
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        return nullptr;
    }
    cairo_t* cr = cairo_create(surface);
    struct Line {
        const std::string& text;
        double size;
        bool bold;
        double gray;
    };
    // The time takes up to 0.58 of the height and the date 0.2, each in a line 1.3 times its size,
    // and a text wider than the picture shrinks to fit it.
    Line lines[] = { { time, height * 0.58, true, 1.0 }, { date, height * 0.2, false, 0.8 } };
    double block = 0;
    for (auto& line : lines) {
        setFont(cr, line.size, line.bold);
        cairo_text_extents_t wide;
        cairo_text_extents(cr, line.text.c_str(), &wide);
        if (wide.x_advance > width * 0.96)
            line.size *= width * 0.96 / wide.x_advance;
        block += line.size * 1.3;
    }
    double top = std::max(0.0, (height - block) / 2);
    for (auto& line : lines) {
        setFont(cr, line.size, line.bold);
        cairo_font_extents_t font;
        cairo_font_extents(cr, &font);
        std::string text = idleEllipsize(cr, line.text, width);
        cairo_text_extents_t extents;
        cairo_text_extents(cr, text.c_str(), &extents);
        cairo_set_source_rgb(cr, line.gray, line.gray, line.gray);
        cairo_move_to(cr, (width - extents.x_advance) / 2, top + (line.size * 1.3 - (font.ascent + font.descent)) / 2 + font.ascent);
        cairo_show_text(cr, text.c_str());
        top += line.size * 1.3;
    }
    cairo_destroy(cr);
    return surface;
}

cairo_surface_t* drawNotice(const std::string& headline, const std::string& reason, const std::string& hint, int width, int height)
{
    if (width < 1 || height < 1)
        return nullptr;
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        return nullptr;
    }
    cairo_t* cr = cairo_create(surface);
    struct Line {
        const std::string& text;
        double size;
        bool bold;
        double gray;
    };
    // The headline is 0.07 of the height and the others 0.05, each in a line 1.5 times its size.
    // Long text is cut with "...", not shrunk.
    Line lines[] = { { headline, height * 0.07, true, 1.0 }, { reason, height * 0.05, false, 0.7 }, { hint, height * 0.05, false, 0.7 } };
    double block = 0;
    for (auto& line : lines)
        block += line.text.empty() ? 0 : line.size * 1.5;
    double top = std::max(0.0, (height - block) / 2);
    for (auto& line : lines) {
        if (line.text.empty())
            continue;
        setFont(cr, line.size, line.bold);
        cairo_font_extents_t font;
        cairo_font_extents(cr, &font);
        std::string text = idleEllipsize(cr, line.text, width * 0.9);
        cairo_text_extents_t extents;
        cairo_text_extents(cr, text.c_str(), &extents);
        cairo_set_source_rgb(cr, line.gray, line.gray, line.gray);
        cairo_move_to(cr, (width - extents.x_advance) / 2, top + (line.size * 1.5 - (font.ascent + font.descent)) / 2 + font.ascent);
        cairo_show_text(cr, text.c_str());
        top += line.size * 1.5;
    }
    cairo_destroy(cr);
    return surface;
}

std::vector<uint8_t> idleRGBA(cairo_surface_t* surface, int& width, int& height)
{
    width = height = 0;
    if (!usable(surface))
        return { };
    cairo_format_t format = cairo_image_surface_get_format(surface);
    if (format != CAIRO_FORMAT_ARGB32 && format != CAIRO_FORMAT_RGB24)
        return { };
    cairo_surface_flush(surface);
    int w = cairo_image_surface_get_width(surface);
    int h = cairo_image_surface_get_height(surface);
    int stride = cairo_image_surface_get_stride(surface);
    const unsigned char* base = cairo_image_surface_get_data(surface);
    if (!base)
        return { };
    std::vector<uint8_t> out(static_cast<size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y) {
        const uint32_t* in = reinterpret_cast<const uint32_t*>(base + static_cast<size_t>(y) * stride);
        uint8_t* row = out.data() + static_cast<size_t>(y) * w * 4;
        for (int x = 0; x < w; ++x) {
            // A pixel is one native-endian word, alpha in the top byte.
            uint32_t pixel = in[x];
            uint32_t a = format == CAIRO_FORMAT_RGB24 ? 255 : pixel >> 24;
            uint32_t r = (pixel >> 16) & 0xff;
            uint32_t g = (pixel >> 8) & 0xff;
            uint32_t b = pixel & 0xff;
            if (a && a < 255) {
                r = std::min<uint32_t>(255, (r * 255 + a / 2) / a);
                g = std::min<uint32_t>(255, (g * 255 + a / 2) / a);
                b = std::min<uint32_t>(255, (b * 255 + a / 2) / a);
            } else if (!a)
                r = g = b = 0;
            row[x * 4] = static_cast<uint8_t>(r);
            row[x * 4 + 1] = static_cast<uint8_t>(g);
            row[x * 4 + 2] = static_cast<uint8_t>(b);
            row[x * 4 + 3] = static_cast<uint8_t>(a);
        }
    }
    width = w;
    height = h;
    return out;
}

cairo_surface_t* idleSurfaceFromPng(const char* path)
{
    if (!path)
        return nullptr;
    cairo_surface_t* surface = pngSurfaceFromFile(path);
    if (!usable(surface)) {
        cairo_surface_destroy(surface);
        return nullptr;
    }
    return surface;
}

bool idleLoadPng(const char* path, int maxWidth, int maxHeight, std::vector<uint8_t>& rgba, int& width, int& height)
{
    cairo_surface_t* surface = idleSurfaceFromPng(path);
    bool ok = toRGBA(surface, maxWidth, maxHeight, rgba, width, height);
    cairo_surface_destroy(surface);
    return ok;
}

bool idleDecodePng(const uint8_t* data, size_t size, int maxWidth, int maxHeight, std::vector<uint8_t>& rgba, int& width, int& height)
{
    if (!data || !size)
        return false;
    ReadState state { data, size, 0 };
    cairo_surface_t* surface = cairo_image_surface_create_from_png_stream(readBytes, &state);
    bool ok = toRGBA(surface, maxWidth, maxHeight, rgba, width, height);
    cairo_surface_destroy(surface);
    return ok;
}

} // namespace Present
