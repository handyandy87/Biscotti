// The GX2 enums Screen.h names, for the Mac checks. Only the values it uses.

#pragma once

typedef enum GX2SurfaceFormat {
    GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8 = 0x1a,
} GX2SurfaceFormat;

typedef enum GX2TileMode {
    GX2_TILE_MODE_LINEAR_ALIGNED = 1,
} GX2TileMode;

typedef enum GX2CompSel {
    GX2_SQ_SEL_R = 0,
    GX2_SQ_SEL_G = 1,
    GX2_SQ_SEL_B = 2,
    GX2_SQ_SEL_A = 3,
} GX2CompSel;

typedef enum GX2InvalidateMode {
    GX2_INVALIDATE_MODE_TEXTURE = 1 << 1,
} GX2InvalidateMode;
