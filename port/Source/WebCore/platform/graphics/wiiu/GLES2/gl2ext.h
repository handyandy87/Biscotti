// The GLES 2 extensions the Wii U port's GL layer has, by their GL values: BGRA uploads, unpack
// rows and skips, and packed depth and stencil. Every texture can repeat at any size, which is
// OES_texture_npot, with nothing to declare.

#pragma once

#define GL_BGRA_EXT 0x80E1
#define GL_UNPACK_ROW_LENGTH_EXT 0x0CF2
#define GL_UNPACK_SKIP_ROWS_EXT 0x0CF3
#define GL_UNPACK_SKIP_PIXELS_EXT 0x0CF4
#define GL_DEPTH24_STENCIL8_OES 0x88F0
#define GL_DEPTH_STENCIL_OES 0x84F9
#define GL_TEXTURE_EXTERNAL_OES 0x8D65
