// TextMeasure's widths against the per-call surface and context the screens used to make, over
// the strings the screens measure: same numbers, one scratch surface for all of them, a memo that
// stays under its cap, and the same numbers with the memo off.

#include "TextMeasure.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    if (!ok) {
        std::printf("FAIL %s\n", what);
        ++failures;
    }
}

size_t oldSurfaces = 0;

double perCall(const char* family, cairo_font_weight_t weight, double size, const std::string& text)
{
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1);
    ++oldSurfaces;
    cairo_t* cr = cairo_create(surface);
    cairo_select_font_face(cr, family, CAIRO_FONT_SLANT_NORMAL, weight);
    cairo_set_font_size(cr, size);
    cairo_text_extents_t extents;
    cairo_text_extents(cr, text.c_str(), &extents);
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    return extents.x_advance;
}

const std::vector<std::string>& strings()
{
    static const std::vector<std::string> list = {
        "",
        "Send a message",
        "That won't fit in 500 characters",
        "User names and passwords might not save on some websites.",
        "https://www.example.com/a/long/path?with=query&and=more#fragment",
        "Caf\xc3\xa9 \xe2\x80\x94 na\xc3\xafve \xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e",
        "Wide\xe2\x80\xa6",
        "iiiiiiiiiiiiiiiiiiiiiiiiii",
        "WWWWWWWWWWWWWWWWWWWWWWWWWW",
    };
    return list;
}

}

int main()
{
    struct Face {
        const char* family;
        cairo_font_weight_t weight;
        double size;
    };
    const Face faces[] = {
        { "sans-serif", CAIRO_FONT_WEIGHT_NORMAL, 14 },
        { "sans-serif", CAIRO_FONT_WEIGHT_BOLD, 15 },
        { "sans-serif", CAIRO_FONT_WEIGHT_NORMAL, 22 },
        { "sans-serif", CAIRO_FONT_WEIGHT_NORMAL, 1 },
    };

    TextMeasure::reset();
    std::vector<double> expected;
    for (const Face& face : faces) {
        for (const std::string& text : strings())
            expected.push_back(perCall(face.family, face.weight, face.size, text));
    }
    check(oldSurfaces == std::size(faces) * strings().size(), "per-call code makes a surface per call");

    for (int pass = 0; pass < 1000; ++pass) {
        size_t at = 0;
        for (const Face& face : faces) {
            for (const std::string& text : strings()) {
                double width = TextMeasure::advance(face.family, CAIRO_FONT_SLANT_NORMAL, face.weight, face.size, text);
                if (width != expected[at]) {
                    std::printf("FAIL width pass %d face %zu text \"%s\": %g, was %g\n", pass, at, text.c_str(), width, expected[at]);
                    ++failures;
                    return 1;
                }
                ++at;
            }
        }
    }
    TextMeasure::Stats stats = TextMeasure::stats();
    size_t calls = 1000 * std::size(faces) * strings().size();
    check(stats.surfaces == 1, "one scratch surface for every call");
    check(stats.hits + stats.misses == calls, "every call counted");
    check(stats.misses == std::size(faces) * strings().size(), "each font and string measured once");
    std::printf("%zu calls, %zu surface, %zu misses, %zu hits; the per-call code makes %zu surfaces for those calls\n",
        calls, stats.surfaces, stats.misses, stats.hits, calls);

    // A drawing context's own font gives the same numbers, and a different size or weight is a different entry.
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 64, 64);
    cairo_t* cr = cairo_create(surface);
    size_t at = 0;
    for (const Face& face : faces) {
        cairo_select_font_face(cr, face.family, CAIRO_FONT_SLANT_NORMAL, face.weight);
        cairo_set_font_size(cr, face.size);
        for (const std::string& text : strings()) {
            check(TextMeasure::advance(cr, text) == expected[at], "drawing context width");
            ++at;
        }
    }
    cairo_set_font_size(cr, 14);
    cairo_select_font_face(cr, "sans-serif", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    double regular = TextMeasure::advance(cr, "Send a message");
    cairo_select_font_face(cr, "sans-serif", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    double bold = TextMeasure::advance(cr, "Send a message");
    check(regular != bold, "bold keys apart from regular");
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    check(TextMeasure::stats().surfaces == 1, "drawing contexts make no scratch surface");

    // The memo clears at its cap and keeps measuring right.
    TextMeasure::reset();
    size_t before = TextMeasure::stats().misses;
    for (size_t i = 0; i < TextMeasure::kCap * 2 + 5; ++i) {
        std::string text = "row " + std::to_string(i);
        double width = TextMeasure::advance("sans-serif", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL, 14, text);
        if (i % 997 == 0)
            check(width == perCall("sans-serif", CAIRO_FONT_WEIGHT_NORMAL, 14, text), "width past the cap");
    }
    check(TextMeasure::stats().misses - before == TextMeasure::kCap * 2 + 5, "distinct strings all miss");
    check(TextMeasure::state().memo.size() <= TextMeasure::kCap, "memo stays at its cap");

    // Malformed UTF-8 measures 0 and the next string still measures right, on the scratch context and
    // on a drawing context, which stays out of error.
    for (const char* broken : { "a\xff" "b", "\xc0\x80", "\xed\xa0\x80", "\xf4\x90\x80\x80", "\xe2\x82" }) {
        check(TextMeasure::advance("sans-serif", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL, 14, broken) == 0, "malformed text measures 0");
        check(TextMeasure::advance("sans-serif", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL, 14, "Next row") == perCall("sans-serif", CAIRO_FONT_WEIGHT_NORMAL, 14, "Next row"), "width after malformed text");
        TextMeasure::reset();
    }
    check(TextMeasure::wellFormed("\xe2\x82\xac \xf0\x9f\x98\x80 \xef\xbf\xbd"), "well-formed text passes");
    // Noncharacters are valid UTF-8 and cairo draws them, so they measure like cairo does.
    for (const char* nonchar : { "a\xef\xbf\xbf", "a\xef\xbf\xbe", "a\xef\xb7\x90", "a\xf0\x9f\xbf\xbe" }) {
        double width = TextMeasure::advance("sans-serif", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL, 14, nonchar);
        check(TextMeasure::wellFormed(nonchar), "noncharacter is well-formed");
        check(width == perCall("sans-serif", CAIRO_FONT_WEIGHT_NORMAL, 14, nonchar), "noncharacter measures like cairo");
    }
    surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 64, 64);
    cr = cairo_create(surface);
    cairo_select_font_face(cr, "sans-serif", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 14);
    check(TextMeasure::advance(cr, "a\xff") == 0, "malformed text on a drawing context");
    check(cairo_status(cr) == CAIRO_STATUS_SUCCESS, "drawing context stays out of error");
    cairo_destroy(cr);
    cairo_surface_destroy(surface);

    // A scratch context cairo put in error is made again.
    cairo_restore(TextMeasure::scratch());
    check(TextMeasure::advance("sans-serif", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL, 14, "Fresh row") == perCall("sans-serif", CAIRO_FONT_WEIGHT_NORMAL, 14, "Fresh row"), "width after a scratch error");

    // With the memo off every call measures and the numbers don't change.
    setenv("TEXT_MEASURE_CACHE", "0", 1);
    TextMeasure::State& s = TextMeasure::state();
    s.logged = false;
    TextMeasure::reset();
    for (const std::string& text : strings())
        check(TextMeasure::advance("sans-serif", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL, 14, text) == expected[&text - &strings()[0]], "width with the memo off");
    check(!s.memoOn && s.stats.hits == 0 && s.stats.misses == 0, "memo off counts nothing");

    if (failures)
        return 1;
    std::printf("ok text-measure\n");
    return 0;
}
