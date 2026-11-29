// The screensaver card's artwork as a cairo image: a JPEG or a PNG from the bytes the fetch got, with
// the picture's size checked before anything is allocated for it, so a page's file that claims 65500
// pixels a side is refused and not decoded. Needs cairo and libjpeg and nothing of the console's.

#pragma once

#include <algorithm>
#include <cairo.h>
#include <csetjmp>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <jpeglib.h>
#include <string>
#include <vector>

namespace Present {

struct IdleArtLimits {
    // Pixels the decoded picture may have, which is what gets allocated.
    uint64_t mostPixels { 4194304 };
    // Pixels a JPEG's own size may have before it's scaled down, which is what the decode has to walk.
    uint64_t mostSourcePixels { 33554432 };
};

namespace IdleArt {

struct JpegFailure {
    jpeg_error_mgr manager;
    jmp_buf jump;
    cairo_surface_t* surface;
};

inline void jpegFailed(j_common_ptr info)
{
    longjmp(reinterpret_cast<JpegFailure*>(info->err)->jump, 1);
}

inline std::string sizeText(const char* kind, uint64_t width, uint64_t height, const char* what)
{
    char text[96];
    snprintf(text, sizeof(text), "%s %llux%llu %s", kind, static_cast<unsigned long long>(width),
        static_cast<unsigned long long>(height), what);
    return text;
}

// A JPEG as a cairo image, decoded at the smallest of 1/1 to 1/8 its size that keeps its short side
// at least least pixels and its picture within the limits. nullptr when it isn't one or is too big,
// with why saying which.
inline cairo_surface_t* decodeJpeg(const std::vector<uint8_t>& bytes, int least, const IdleArtLimits& limits, std::string& why)
{
    jpeg_decompress_struct info;
    JpegFailure failure;
    failure.surface = nullptr;
    info.err = jpeg_std_error(&failure.manager);
    failure.manager.error_exit = jpegFailed;
    std::vector<uint8_t> row;
    if (setjmp(failure.jump)) {
        jpeg_destroy_decompress(&info);
        if (failure.surface)
            cairo_surface_destroy(failure.surface);
        if (why.empty())
            why = "not a readable JPEG";
        return nullptr;
    }
    jpeg_create_decompress(&info);
    jpeg_mem_src(&info, bytes.data(), bytes.size());
    jpeg_read_header(&info, TRUE);
    uint64_t width = info.image_width, height = info.image_height;
    if (!width || !height || width * height > limits.mostSourcePixels) {
        why = sizeText("JPEG", width, height, "is over the source pixel cap");
        jpeg_destroy_decompress(&info);
        return nullptr;
    }
    info.out_color_space = JCS_RGB;
    unsigned shortSide = std::min(info.image_width, info.image_height);
    info.scale_num = 1;
    info.scale_denom = 1;
    while (info.scale_denom < 8 && shortSide / (info.scale_denom * 2) >= static_cast<unsigned>(std::max(least, 1)))
        info.scale_denom *= 2;
    jpeg_calc_output_dimensions(&info);
    while (info.scale_denom < 8 && static_cast<uint64_t>(info.output_width) * info.output_height > limits.mostPixels) {
        info.scale_denom *= 2;
        jpeg_calc_output_dimensions(&info);
    }
    if (!info.output_width || !info.output_height
        || static_cast<uint64_t>(info.output_width) * info.output_height > limits.mostPixels) {
        why = sizeText("JPEG", info.output_width, info.output_height, "is over the pixel cap");
        jpeg_destroy_decompress(&info);
        return nullptr;
    }
    jpeg_start_decompress(&info);
    failure.surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24, info.output_width, info.output_height);
    unsigned char* pixels = cairo_surface_status(failure.surface) == CAIRO_STATUS_SUCCESS ? cairo_image_surface_get_data(failure.surface) : nullptr;
    if (!pixels || info.output_components != 3) {
        why = "no memory for the picture";
        jpeg_destroy_decompress(&info);
        cairo_surface_destroy(failure.surface);
        return nullptr;
    }
    int stride = cairo_image_surface_get_stride(failure.surface);
    row.resize(static_cast<size_t>(info.output_width) * 3);
    cairo_surface_flush(failure.surface);
    while (info.output_scanline < info.output_height) {
        uint8_t* line = row.data();
        auto* out = reinterpret_cast<uint32_t*>(pixels + static_cast<size_t>(info.output_scanline) * stride);
        if (!jpeg_read_scanlines(&info, &line, 1))
            break;
        for (unsigned x = 0; x < info.output_width; ++x)
            out[x] = 0xff000000u | row[x * 3] << 16 | row[x * 3 + 1] << 8 | row[x * 3 + 2];
    }
    jpeg_finish_decompress(&info);
    jpeg_destroy_decompress(&info);
    cairo_surface_mark_dirty(failure.surface);
    return failure.surface;
}

struct PngReader {
    const std::vector<uint8_t>* bytes;
    size_t at;
};

inline cairo_status_t readPng(void* closure, unsigned char* data, unsigned int length)
{
    auto* reader = static_cast<PngReader*>(closure);
    if (reader->at + length > reader->bytes->size())
        return CAIRO_STATUS_READ_ERROR;
    memcpy(data, reader->bytes->data() + reader->at, length);
    reader->at += length;
    return CAIRO_STATUS_SUCCESS;
}

inline uint32_t bigEndian(const uint8_t* at)
{
    return static_cast<uint32_t>(at[0]) << 24 | at[1] << 16 | at[2] << 8 | at[3];
}

} // namespace IdleArt

// The picture in bytes, as a PNG or else a JPEG, at most limits.mostPixels once decoded, with a short
// side of at least least where a JPEG can be made smaller. nullptr when it isn't a picture, is over
// the limits or can't be allocated, with why saying which. The caller owns the surface.
inline cairo_surface_t* decodeIdleArt(const std::vector<uint8_t>& bytes, int least, const IdleArtLimits& limits, std::string& why)
{
    static const uint8_t pngSignature[] = { 0x89, 'P', 'N', 'G' };
    why.clear();
    if (bytes.size() > 4 && !memcmp(bytes.data(), pngSignature, 4)) {
        // The size is in the header chunk after the 8 byte signature, so it's known before cairo decodes.
        if (bytes.size() < 24 || memcmp(bytes.data() + 12, "IHDR", 4)) {
            why = "not a readable PNG";
            return nullptr;
        }
        uint64_t width = IdleArt::bigEndian(bytes.data() + 16), height = IdleArt::bigEndian(bytes.data() + 20);
        if (!width || !height || width * height > limits.mostPixels) {
            why = IdleArt::sizeText("PNG", width, height, "is over the pixel cap");
            return nullptr;
        }
        IdleArt::PngReader reader { &bytes, 0 };
        cairo_surface_t* surface = cairo_image_surface_create_from_png_stream(IdleArt::readPng, &reader);
        if (cairo_surface_status(surface) == CAIRO_STATUS_SUCCESS)
            return surface;
        cairo_surface_destroy(surface);
        why = "not a readable PNG";
        return nullptr;
    }
    return IdleArt::decodeJpeg(bytes, least, limits, why);
}

} // namespace Present
