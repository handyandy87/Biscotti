// Enough of GX2's texture for the Mac checks to pass pictures around.

#pragma once

#include <stdint.h>

typedef struct GX2Surface {
    void* image;
    uint32_t imageSize;
    uint32_t width;
    uint32_t height;
} GX2Surface;

// Named, since Biscotti.h declares struct GX2Texture ahead.
typedef struct GX2Texture {
    GX2Surface surface;
} GX2Texture;
