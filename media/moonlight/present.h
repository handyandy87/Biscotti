// Draws a decoded frame over the whole TV and the whole GamePad through WHBGfx, with the screen's
// NV12 shaders. present.c has where the code came from and what changed.

#pragma once

#include "decode.h"

#ifdef __cplusplus
extern "C" {
#endif

// After WHBGfxInit.
void wiiu_present_init(void);
void wiiu_setup_renderstate(void);

// Waits for the next free buffer, draws the frame to both screens and swaps. The picture is width x
// height of the textures' top left, and wiiu_present_draw draws all of them, padding rows too.
void wiiu_present_draw(yuv_texture_t* tex);
void wiiu_present_draw_picture(yuv_texture_t* tex, int width, int height);

void wiiu_present_fini(void);

#ifdef __cplusplus
}
#endif
