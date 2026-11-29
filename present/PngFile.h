// A PNG file into a cairo image surface, read whole through CardFile.h instead of the FILE*
// cairo_image_surface_create_from_png opens. The surface is the one that call gives: in error
// FILE_NOT_FOUND for a missing file, NO_MEMORY when there's no memory to open it, READ_ERROR for any
// other file it can't read, and cairo's own answer for the bytes. Never null.
//
// Internal.

#pragma once

#include "CardFile.h"

#include <cairo.h>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace Present {

struct PngFileBytes {
    const uint8_t* at;
    size_t left;
    cairo_status_t error;
};

inline cairo_status_t readPngFileBytes(void* closure, unsigned char* out, unsigned int length)
{
    auto* bytes = static_cast<PngFileBytes*>(closure);
    if (bytes->error != CAIRO_STATUS_SUCCESS)
        return bytes->error;
    if (length > bytes->left)
        return CAIRO_STATUS_READ_ERROR;
    std::memcpy(out, bytes->at, length);
    bytes->at += length;
    bytes->left -= length;
    return CAIRO_STATUS_SUCCESS;
}

inline cairo_surface_t* pngSurfaceFromFile(const std::string& path)
{
    std::vector<uint8_t> file;
    PngFileBytes bytes { nullptr, 0, CAIRO_STATUS_SUCCESS };
    if (readFile(path, file, SIZE_MAX)) {
        bytes.at = file.data();
        bytes.left = file.size();
    } else if (errno == ENOENT) {
        bytes.error = CAIRO_STATUS_FILE_NOT_FOUND;
    } else if (errno == ENOMEM) {
        bytes.error = CAIRO_STATUS_NO_MEMORY;
    } else {
        bytes.error = CAIRO_STATUS_READ_ERROR;
    }
    // A read that fails hands its status to the surface cairo gives back.
    return cairo_image_surface_create_from_png_stream(readPngFileBytes, &bytes);
}

} // namespace Present
