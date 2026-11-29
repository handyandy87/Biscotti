// Biscotti::Canvas on the Mac with MacPorts' cairo and FreeType: every pixel a call changes is
// inside the dirty region it reports, clips cut both the drawing and the region, fills land on the
// color asked for, PNGs load from a file the way cairo's loader does and from memory, and text
// measures the way it draws.
//
//   draw2d-canvas-test <font.ttf> <image.png> [out.png]
//
// With out.png it also draws a sheet of everything for a look.

#include "Biscotti2D.h"
#include "PngFile.h"

#include <algorithm>
#include <cairo.h>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <fstream>
#include <functional>
#include <iterator>
#include <thread>
#include <unistd.h>
#include <vector>

// Set, cairo_create hands back the error context cairo gives when it runs out of memory.
static bool failCairoCreate = false;

extern "C" cairo_t* cairo_create(cairo_surface_t* target)
{
    using Create = cairo_t* (*)(cairo_surface_t*);
    static Create real = reinterpret_cast<Create>(dlsym(RTLD_NEXT, "cairo_create"));
    return real(failCairoCreate ? nullptr : target);
}

// Calls to cairo's own PNG file loader, which opens a FILE*.
static int cairoPngFileCalls = 0;

extern "C" cairo_surface_t* cairo_image_surface_create_from_png(const char* path)
{
    using Load = cairo_surface_t* (*)(const char*);
    static Load real = reinterpret_cast<Load>(dlsym(RTLD_NEXT, "cairo_image_surface_create_from_png"));
    ++cairoPngFileCalls;
    return real(path);
}

namespace {

int failures = 0;

// Variadic, so a braced box in the condition stays one argument.
#define CHECK(...)                                                          \
    do {                                                                    \
        if (!(__VA_ARGS__)) {                                               \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #__VA_ARGS__); \
            ++failures;                                                     \
        }                                                                   \
    } while (0)

constexpr int kWidth = 320;
constexpr int kHeight = 200;

struct Pixels {
    std::vector<uint32_t> words = std::vector<uint32_t>(kWidth * kHeight, 0);
    uint32_t at(int x, int y) const { return words[y * kWidth + x]; }
};

// Runs draw on a blank canvas and checks that whatever changed is inside the dirty region, and that
// something did. Returns the pixels.
Pixels inside(const char* what, const std::function<void(Biscotti::Canvas&)>& draw)
{
    Pixels pixels;
    Biscotti::Canvas canvas(pixels.words.data(), kWidth, kHeight, kWidth * 4);
    CHECK(canvas.ok());
    draw(canvas);
    const Biscotti::DirtyRegion& region = canvas.dirty();
    int changed = 0;
    int outside = 0;
    for (int y = 0; y < kHeight; ++y) {
        for (int x = 0; x < kWidth; ++x) {
            if (!pixels.at(x, y))
                continue;
            ++changed;
            bool in = false;
            for (const Biscotti::Box& box : region.boxes())
                in = in || (x >= box.x && x < box.right() && y >= box.y && y < box.bottom());
            outside += !in;
        }
    }
    if (outside || !changed)
        fprintf(stderr, "%s: %d changed, %d outside the dirty region\n", what, changed, outside);
    CHECK(changed > 0);
    CHECK(outside == 0);
    return pixels;
}

void shapes()
{
    Pixels filled = inside("fillRect", [](Biscotti::Canvas& canvas) { canvas.fillRect(10, 20, 30, 40, 0xff0000ff); });
    // Premultiplied ARGB in a word: opaque red.
    CHECK(filled.at(10, 20) == 0xffff0000);
    CHECK(filled.at(39, 59) == 0xffff0000);
    CHECK(filled.at(40, 20) == 0);
    CHECK(filled.at(9, 20) == 0);

    Pixels half = inside("fillRect half", [](Biscotti::Canvas& canvas) { canvas.fillRect(0, 0, 4, 4, 0x00ff0080); });
    uint32_t word = half.at(1, 1);
    CHECK((word >> 24) >= 0x7f && (word >> 24) <= 0x81);
    CHECK(((word >> 8) & 0xff) == (word >> 24));

    inside("strokeRect", [](Biscotti::Canvas& canvas) { canvas.strokeRect(50.5f, 50.5f, 100, 60, 5, 0xffffffff); });
    inside("fillRoundRect", [](Biscotti::Canvas& canvas) { canvas.fillRoundRect(5, 5, 200, 100, 30, 0x2050ffff); });
    inside("strokeRoundRect", [](Biscotti::Canvas& canvas) { canvas.strokeRoundRect(5, 5, 200, 100, 30, 7, 0x2050ffff); });
    inside("line", [](Biscotti::Canvas& canvas) { canvas.line(3, 190, 310, 7, 2.5f, 0xffffffff); });
    inside("line flat", [](Biscotti::Canvas& canvas) { canvas.line(3, 100, 310, 100, 1, 0xffffffff); });

    // A box past the edges only counts what's on the canvas.
    Pixels pixels;
    Biscotti::Canvas canvas(pixels.words.data(), kWidth, kHeight, kWidth * 4);
    canvas.fillRect(-50, -50, 100, 100, 0xffffffff);
    Biscotti::Box bounds = canvas.dirty().bounds();
    CHECK(bounds.x == 0 && bounds.y == 0 && bounds.width == 50 && bounds.height == 50);
    auto rows = canvas.takeDirtyRows();
    CHECK(rows.size() == 1 && rows[0].top == 0 && rows[0].bottom == 50);
    CHECK(canvas.dirty().empty());

    // Clear is the whole clip, alpha and all.
    Pixels cleared = inside("clear", [](Biscotti::Canvas& canvas) { canvas.clear(0x10203040); });
    CHECK(cleared.at(0, 0) == cleared.at(kWidth - 1, kHeight - 1));
}

void clips()
{
    Pixels pixels = inside("clip", [](Biscotti::Canvas& canvas) {
        canvas.pushClip({ 100, 50, 40, 30 });
        canvas.fillRect(0, 0, kWidth, kHeight, 0xffffffff);
        CHECK(canvas.dirty().bounds().x == 100 && canvas.dirty().bounds().width == 40);
        canvas.pushClip({ 0, 0, 120, 60 });
        CHECK(canvas.clip().x == 100 && canvas.clip().width == 20 && canvas.clip().height == 10);
        canvas.popClip();
        canvas.popClip();
        // One pop too many leaves the whole canvas.
        canvas.popClip();
        CHECK(canvas.clip().width == kWidth);
    });
    CHECK(pixels.at(100, 50) == 0xffffffff);
    CHECK(pixels.at(139, 79) == 0xffffffff);
    CHECK(pixels.at(99, 50) == 0);
    CHECK(pixels.at(140, 79) == 0);
    CHECK(pixels.at(100, 80) == 0);

    // Clear under a clip only clears the clip.
    Pixels cleared = inside("clear clip", [](Biscotti::Canvas& canvas) {
        canvas.pushClip({ 10, 10, 10, 10 });
        canvas.clear(0xffffffff);
        canvas.popClip();
    });
    CHECK(cleared.at(10, 10) == 0xffffffff);
    CHECK(cleared.at(20, 10) == 0);
}

// pngSurfaceFromFile gives the surface cairo's file loader gives, for a PNG, a missing file, a
// folder, an empty file and a cut one.
void pngFiles(const char* path)
{
    std::ifstream in(path, std::ios::binary);
    std::string png((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(png.size() > 100);
    char folder[] = "/tmp/png-file-test.XXXXXX";
    CHECK(mkdtemp(folder));
    std::string empty = std::string(folder) + "/empty.png";
    std::string cut = std::string(folder) + "/cut.png";
    CHECK(Present::writeFile(empty, ""));
    CHECK(Present::writeFile(cut, png.substr(0, png.size() / 2)));
    for (const std::string& file : { std::string(path), std::string(folder) + "/none.png", std::string(folder), empty, cut }) {
        cairo_surface_t* ours = Present::pngSurfaceFromFile(file);
        cairo_surface_t* cairos = cairo_image_surface_create_from_png(file.c_str());
        CHECK(ours && cairo_surface_status(ours) == cairo_surface_status(cairos));
        CHECK(cairo_surface_get_type(ours) == cairo_surface_get_type(cairos));
        if (cairo_surface_status(cairos) == CAIRO_STATUS_SUCCESS) {
            int height = cairo_image_surface_get_height(cairos);
            int stride = cairo_image_surface_get_stride(cairos);
            cairo_surface_flush(ours);
            cairo_surface_flush(cairos);
            CHECK(cairo_image_surface_get_width(ours) == cairo_image_surface_get_width(cairos));
            CHECK(cairo_image_surface_get_height(ours) == height && cairo_image_surface_get_stride(ours) == stride);
            CHECK(cairo_image_surface_get_format(ours) == cairo_image_surface_get_format(cairos));
            CHECK(std::equal(cairo_image_surface_get_data(ours), cairo_image_surface_get_data(ours) + height * stride,
                cairo_image_surface_get_data(cairos)));
        }
        cairo_surface_destroy(ours);
        cairo_surface_destroy(cairos);
    }
    CHECK(cairo_surface_status(Present::pngSurfaceFromFile(std::string(folder) + "/none.png")) == CAIRO_STATUS_FILE_NOT_FOUND);
    CHECK(cairo_surface_status(Present::pngSurfaceFromFile(folder)) == CAIRO_STATUS_READ_ERROR);
    remove(empty.c_str());
    remove(cut.c_str());
    rmdir(folder);
}

void images(const char* path)
{
    int calls = cairoPngFileCalls;
    auto fromFile = Biscotti::Image::fromFile(path);
    CHECK(fromFile && fromFile->width() > 0 && fromFile->height() > 0);
    CHECK(!Biscotti::Image::fromFile("/nonexistent/none.png"));
    CHECK(cairoPngFileCalls == calls);
    std::vector<uint8_t> bytes;
    if (FILE* file = fopen(path, "rb")) {
        uint8_t chunk[4096];
        size_t read;
        while ((read = fread(chunk, 1, sizeof(chunk), file)) > 0)
            bytes.insert(bytes.end(), chunk, chunk + read);
        fclose(file);
    }
    auto fromMemory = Biscotti::Image::fromMemory(bytes.data(), bytes.size());
    CHECK(fromMemory && fromFile && fromMemory->width() == fromFile->width());
    CHECK(!Biscotti::Image::fromMemory(bytes.data(), bytes.size() / 2));
    const char junk[] = "not a png";
    CHECK(!Biscotti::Image::fromMemory(junk, sizeof(junk)));
    if (!fromFile || !fromMemory)
        return;
    inside("image", [&](Biscotti::Canvas& canvas) { canvas.image(*fromFile, 10, 10); });
    inside("image scaled", [&](Biscotti::Canvas& canvas) { canvas.image(*fromMemory, 200.5f, 20.25f, 50, 33, 0.5f); });
}

void text(const char* path)
{
    auto font = Biscotti::Font::fromFile(path);
    CHECK(font);
    CHECK(!Biscotti::Font::fromFile("/nonexistent/none.ttf"));
    CHECK(!Biscotti::Font::fromFile("/"));
    const char junk[] = "not a font";
    CHECK(!Biscotti::Font::fromMemory(junk, sizeof(junk)));
    // On the Mac there's no system font.
    CHECK(!Biscotti::Font::system());
    if (!font)
        return;

    Pixels pixels;
    Biscotti::Canvas canvas(pixels.words.data(), kWidth, kHeight, kWidth * 4);
    Biscotti::TextSize small = canvas.measure(*font, "Biscotti2D", 16);
    Biscotti::TextSize big = canvas.measure(*font, "Biscotti2D", 32);
    Biscotti::TextSize longer = canvas.measure(*font, "Biscotti2D Biscotti2D", 16);
    CHECK(small.width > 0 && small.height > 0 && small.ascent > 0 && small.ascent < small.height);
    CHECK(big.width > small.width * 1.8f && big.width < small.width * 2.2f);
    CHECK(big.height > small.height * 1.8f);
    CHECK(longer.width > small.width * 2);
    CHECK(canvas.measure(*font, "", 16).width == 0);
    // Bytes that aren't UTF-8 measure as their replacement characters, and long runs as short ones.
    std::string broken = "a\xff" "b\xe2\x82";
    CHECK(canvas.measure(*font, broken, 16).width == canvas.measure(*font, Biscotti::wellFormedUtf8(broken), 16).width);
    CHECK(canvas.measure(*font, std::string(300, 'a'), 16).width > 10 * canvas.measure(*font, std::string(20, 'a'), 16).width);

    // The ink lands inside the measured box, past the left edge only by the bearing.
    Pixels drawn = inside("text", [&](Biscotti::Canvas& canvas) { canvas.text(*font, "Biscotti2D gjpqy", 20, 30, 24, 0xffffffff); });
    Biscotti::TextSize measured = canvas.measure(*font, "Biscotti2D gjpqy", 24);
    int inkTop = kHeight;
    int inkBottom = 0;
    int inkRight = 0;
    for (int y = 0; y < kHeight; ++y) {
        for (int x = 0; x < kWidth; ++x) {
            if (drawn.at(x, y)) {
                inkTop = std::min(inkTop, y);
                inkBottom = std::max(inkBottom, y + 1);
                inkRight = std::max(inkRight, x + 1);
            }
        }
    }
    CHECK(inkTop >= 30);
    CHECK(inkBottom <= 30 + measured.height + 1);
    CHECK(inkRight <= 20 + measured.width + 2);
    CHECK(inkRight >= 20 + measured.width - 4);

    // Bytes that aren't UTF-8 still draw, as U+FFFD.
    CHECK(Biscotti::wellFormedUtf8("a\xff" "b") == "a\xef\xbf\xbd" "b");
    CHECK(Biscotti::wellFormedUtf8("\xe2\x82\xac") == "\xe2\x82\xac");
    CHECK(Biscotti::wellFormedUtf8("\xed\xa0\x80") == "\xef\xbf\xbd\xef\xbf\xbd\xef\xbf\xbd");
    inside("text bad bytes", [&](Biscotti::Canvas& canvas) { canvas.text(*font, "ok \xc3", 5, 5, 20, 0xffffffff); });
    inside("text clipped", [&](Biscotti::Canvas& canvas) {
        canvas.pushClip({ 0, 0, 40, 200 });
        canvas.text(*font, "a long line that runs out of its clip", 5, 5, 20, 0xffffffff);
        CHECK(canvas.dirty().bounds().right() <= 40);
        canvas.popClip();
    });
}

void sheet(const char* fontPath, const char* imagePath, const char* out)
{
    Pixels pixels;
    Biscotti::Canvas canvas(pixels.words.data(), kWidth, kHeight, kWidth * 4);
    canvas.clear(0x1c2430ff);
    canvas.fillRect(10, 10, 60, 40, 0xe04040ff);
    canvas.strokeRect(80, 10, 60, 40, 3, 0xf0c040ff);
    canvas.fillRoundRect(150, 10, 60, 40, 10, 0x40c070ff);
    canvas.strokeRoundRect(220, 10, 60, 40, 10, 2, 0xb070f0ff);
    canvas.line(10, 60, 300, 70, 2, 0xffffffff);
    if (auto image = Biscotti::Image::fromFile(imagePath))
        canvas.image(*image, 10, 80, 96, 96);
    if (auto font = Biscotti::Font::fromFile(fontPath)) {
        canvas.text(*font, "Biscotti2D", 120, 90, 32, 0xffffffff);
        Biscotti::TextSize measured = canvas.measure(*font, "Biscotti2D", 32);
        canvas.line(120, 90 + measured.height + 2, 120 + measured.width, 90 + measured.height + 2, 2, 0x40a0ffff);
        canvas.pushClip({ 120, 150, 120, 30 });
        canvas.fillRoundRect(100, 140, 200, 80, 20, 0x3070c0ff);
        canvas.text(*font, "clipped at the edge", 125, 155, 20, 0xffe080ff);
        canvas.popClip();
    }
    cairo_surface_t* surface = cairo_image_surface_create_for_data(reinterpret_cast<unsigned char*>(pixels.words.data()), CAIRO_FORMAT_ARGB32,
        kWidth, kHeight, kWidth * 4);
    cairo_surface_write_to_png(surface, out);
    cairo_surface_destroy(surface);
}

} // namespace

// A canvas whose cairo context came back in error says so and draws nothing.
void errorContext()
{
    Pixels pixels;
    failCairoCreate = true;
    Biscotti::Canvas canvas(pixels.words.data(), kWidth, kHeight, kWidth * 4);
    failCairoCreate = false;
    CHECK(!canvas.ok());
    canvas.fillRect(0, 0, kWidth, kHeight, 0xff0000ff);
    CHECK(pixels.at(10, 10) == 0);
}

// Fonts made on several threads at once, the first ones in the process, all load.
void fontsAtOnce(const char* fontPath)
{
    std::ifstream file(fontPath, std::ios::binary);
    std::vector<char> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    CHECK(!bytes.empty());
    constexpr int kThreads = 8;
    bool loaded[kThreads] = { };
    std::vector<std::thread> threads;
    for (int i = 0; i < kThreads; ++i)
        threads.emplace_back([&, i] { loaded[i] = Biscotti::Font::fromMemory(bytes.data(), bytes.size()) != nullptr; });
    for (auto& thread : threads)
        thread.join();
    for (bool one : loaded)
        CHECK(one);
}

int main(int argc, char** argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: draw2d-canvas-test <font.ttf> <image.png> [out.png]\n");
        return 2;
    }
    fontsAtOnce(argv[1]);
    errorContext();
    shapes();
    clips();
    pngFiles(argv[2]);
    images(argv[2]);
    text(argv[1]);
    if (argc > 3)
        sheet(argv[1], argv[2], argv[3]);
    if (failures) {
        fprintf(stderr, "draw2d-canvas-test: %d failed\n", failures);
        return 1;
    }
    printf("draw2d-canvas-test: passed\n");
    return 0;
}
