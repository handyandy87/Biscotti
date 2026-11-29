// IdleArt.h on the Mac: a small JPEG and PNG that decode, JPEGs and PNGs whose headers claim a size
// over the limits that are refused without being decoded, and files that aren't pictures. make
// idle-art-test runs it.

#include "IdleArt.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace Present;

static int failures = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);   \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

static std::vector<uint8_t> jpegOf(int width, int height)
{
    jpeg_compress_struct info;
    jpeg_error_mgr error;
    info.err = jpeg_std_error(&error);
    jpeg_create_compress(&info);
    unsigned char* out = nullptr;
    unsigned long size = 0;
    jpeg_mem_dest(&info, &out, &size);
    info.image_width = width;
    info.image_height = height;
    info.input_components = 3;
    info.in_color_space = JCS_RGB;
    jpeg_set_defaults(&info);
    jpeg_start_compress(&info, TRUE);
    std::vector<uint8_t> row(static_cast<size_t>(width) * 3);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            row[x * 3] = 200;
            row[x * 3 + 1] = static_cast<uint8_t>(x);
            row[x * 3 + 2] = static_cast<uint8_t>(y);
        }
        unsigned char* line = row.data();
        jpeg_write_scanlines(&info, &line, 1);
    }
    jpeg_finish_compress(&info);
    std::vector<uint8_t> bytes(out, out + size);
    jpeg_destroy_compress(&info);
    free(out);
    return bytes;
}

// The size the frame header says, which is all the decoder reads before it decides.
static std::vector<uint8_t> claiming(std::vector<uint8_t> jpeg, int width, int height)
{
    for (size_t i = 0; i + 9 < jpeg.size(); ++i) {
        if (jpeg[i] == 0xff && jpeg[i + 1] == 0xc0) {
            jpeg[i + 5] = height >> 8;
            jpeg[i + 6] = height & 255;
            jpeg[i + 7] = width >> 8;
            jpeg[i + 8] = width & 255;
            return jpeg;
        }
    }
    return { };
}

static cairo_status_t keep(void* closure, const unsigned char* data, unsigned int length)
{
    auto* bytes = static_cast<std::vector<uint8_t>*>(closure);
    bytes->insert(bytes->end(), data, data + length);
    return CAIRO_STATUS_SUCCESS;
}

static std::vector<uint8_t> pngOf(int width, int height)
{
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    std::vector<uint8_t> bytes;
    cairo_surface_write_to_png_stream(surface, keep, &bytes);
    cairo_surface_destroy(surface);
    return bytes;
}

static void writeBigEndian(std::vector<uint8_t>& bytes, size_t at, uint32_t value)
{
    for (int i = 0; i < 4; ++i)
        bytes[at + i] = value >> (24 - 8 * i);
}

static void decodes()
{
    IdleArtLimits limits;
    std::string why;
    auto jpeg = jpegOf(96, 64);
    cairo_surface_t* surface = decodeIdleArt(jpeg, 64, limits, why);
    CHECK(surface);
    if (surface) {
        CHECK(cairo_image_surface_get_width(surface) == 96 && cairo_image_surface_get_height(surface) == 64);
        const uint32_t* pixels = reinterpret_cast<const uint32_t*>(cairo_image_surface_get_data(surface));
        CHECK(pixels[0] == 0xffc80000u);
        cairo_surface_destroy(surface);
    }
    CHECK(why.empty());

    surface = decodeIdleArt(jpegOf(640, 480), 60, limits, why);
    CHECK(surface && cairo_image_surface_get_width(surface) == 80 && cairo_image_surface_get_height(surface) == 60);
    if (surface)
        cairo_surface_destroy(surface);

    surface = decodeIdleArt(pngOf(40, 30), 1, limits, why);
    CHECK(surface && cairo_image_surface_get_width(surface) == 40 && cairo_image_surface_get_height(surface) == 30);
    if (surface)
        cairo_surface_destroy(surface);

    // Over the cap at full size but under it scaled down: it comes out smaller, not refused.
    surface = decodeIdleArt(jpegOf(3000, 2000), 1, limits, why);
    CHECK(surface);
    if (surface) {
        uint64_t pixels = static_cast<uint64_t>(cairo_image_surface_get_width(surface)) * cairo_image_surface_get_height(surface);
        CHECK(pixels <= limits.mostPixels);
        cairo_surface_destroy(surface);
    }
}

static void refuses()
{
    IdleArtLimits limits;
    std::string why;
    auto small = jpegOf(8, 8);

    CHECK(!decodeIdleArt(claiming(small, 65500, 65500), 300, limits, why));
    CHECK(why.find("65500x65500") != std::string::npos);
    CHECK(!decodeIdleArt(claiming(small, 7000, 7000), 300, limits, why));
    CHECK(why.find("source pixel cap") != std::string::npos);
    CHECK(!decodeIdleArt(claiming(small, 0, 0), 300, limits, why));

    IdleArtLimits tight;
    tight.mostPixels = 65536;
    CHECK(!decodeIdleArt(claiming(small, 4000, 4000), 1, tight, why));
    CHECK(why.find("pixel cap") != std::string::npos);

    auto png = pngOf(4, 4);
    writeBigEndian(png, 16, 60000);
    writeBigEndian(png, 20, 60000);
    CHECK(!decodeIdleArt(png, 1, limits, why));
    CHECK(why.find("60000x60000") != std::string::npos);
    writeBigEndian(png, 16, 0);
    CHECK(!decodeIdleArt(png, 1, limits, why));

    // Under the cap in the header but cut short.
    auto cut = pngOf(40, 30);
    cut.resize(cut.size() / 2);
    CHECK(!decodeIdleArt(cut, 1, limits, why));
    CHECK(!why.empty());
    auto shortPng = pngOf(40, 30);
    shortPng.resize(14);
    CHECK(!decodeIdleArt(shortPng, 1, limits, why));

    auto truncatedJpeg = jpegOf(96, 64);
    truncatedJpeg.resize(40);
    CHECK(!decodeIdleArt(truncatedJpeg, 1, limits, why));
    CHECK(!decodeIdleArt({ }, 1, limits, why));
    CHECK(!decodeIdleArt(std::vector<uint8_t>(500, 0x41), 1, limits, why));
    CHECK(!why.empty());
}

int main()
{
    decodes();
    refuses();
    if (failures) {
        std::printf("idle-art-test: %d failed\n", failures);
        return 1;
    }
    std::printf("idle-art-test: all passed\n");
    return 0;
}
