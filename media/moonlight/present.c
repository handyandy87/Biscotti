// From moonlight-wiiu by GaryOderNichts, src/wiiu/wiiu.c at commit 760e776193f9, GPL-3.0.
// moonlight-wiiu is a port of Moonlight Embedded, which is GPL-3.0 as well.
//
// Changed for the player: the frame queue, and skipping frames when drawing falls behind, belong
// to the caller now, so drawing takes the frame to show, and errors go to the system log. The
// picture gets drawn with the screen's shaders, the way the apps show it: cropped to its own size,
// read bilinear, and averaged over each pixel past 1.2:1 smaller unless VIDEO_DOWNSCALE=0.

#include "present.h"

#include <coreinit/debug.h>
#include <gx2/draw.h>
#include <gx2/mem.h>
#include <gx2/registers.h>
#include <gx2/sampler.h>
#include <gx2/shaders.h>
#include <whb/gfx.h>

#include <malloc.h>
#include <stdalign.h>
#include <stdlib.h>
#include <string.h>

#include "../../present/shaders/nv12.h"
#include "../../present/shaders/nv12down.h"

// Four corners of clip-space position and texture coordinate, the way quad.vert reads them.
#define QUAD_SIZE (4 * 4 * sizeof(float))
#define QUAD_STRIDE (4 * sizeof(float))
#define DOWNSCALE_FROM 1.2f

static GX2Sampler sampler;
static WHBGfxShaderGroup pictureShader;
static WHBGfxShaderGroup downscaleShader;
static int downscaleLoaded;
static uint32_t lumaTexelsRegister;
static uint32_t chromaTexelsRegister;
// Each shader's range and matrix registers. The pictures here always get BT.709's limited range:
// luma's offset and scale, chroma's, then Cr to red, Cb to green, Cr to green and Cb to blue.
static uint32_t pictureRange;
static uint32_t pictureMatrix;
static uint32_t downscaleRange;
static uint32_t downscaleMatrix;
static const float bt709Range[4] = { 16.0f / 255, 255.0f / 219, 128.0f / 255, 255.0f / 224 };
static const float bt709Matrix[4] = { 1.5748f, 0.1873f, 0.4681f, 1.8556f };
// -1 until the first picture reads VIDEO_DOWNSCALE.
static int downscale = -1;

static float* quad;
static float quadU;
static float quadV;
// What the log last said for each screen: the picture's size and the scale in hundredths.
static int logged[2][3];

static int loadShader(WHBGfxShaderGroup* group, const unsigned char* gsh)
{
  if (!WHBGfxLoadGFDShaderGroup(group, 0, gsh))
    return 0;
  WHBGfxInitShaderAttribute(group, "in_pos", 0, 0, GX2_ATTRIB_FORMAT_FLOAT_32_32);
  WHBGfxInitShaderAttribute(group, "in_texCoord", 0, 8, GX2_ATTRIB_FORMAT_FLOAT_32_32);
  if (!WHBGfxInitFetchShader(group)) {
    WHBGfxFreeShaderGroup(group);
    return 0;
  }
  return 1;
}

void wiiu_present_init(void)
{
  if (loadShader(&pictureShader, nv12_gsh)) {
    GX2UniformVar* range = GX2GetPixelUniformVar(pictureShader.pixelShader, "range");
    GX2UniformVar* matrix = GX2GetPixelUniformVar(pictureShader.pixelShader, "matrix");
    if (range && matrix) {
      pictureRange = range->offset;
      pictureMatrix = matrix->offset;
    } else
      OSReport("present: the video shader is missing a uniform\n");
  } else
    OSReport("present: the video shader didn't load\n");
  if (loadShader(&downscaleShader, nv12down_gsh)) {
    GX2UniformVar* luma = GX2GetPixelUniformVar(downscaleShader.pixelShader, "lumaTexels");
    GX2UniformVar* chroma = GX2GetPixelUniformVar(downscaleShader.pixelShader, "chromaTexels");
    GX2UniformVar* range = GX2GetPixelUniformVar(downscaleShader.pixelShader, "range");
    GX2UniformVar* matrix = GX2GetPixelUniformVar(downscaleShader.pixelShader, "matrix");
    if (luma && chroma && range && matrix) {
      lumaTexelsRegister = luma->offset;
      chromaTexelsRegister = chroma->offset;
      downscaleRange = range->offset;
      downscaleMatrix = matrix->offset;
      downscaleLoaded = 1;
    } else
      WHBGfxFreeShaderGroup(&downscaleShader);
  }
  if (!downscaleLoaded)
    OSReport("present: the downscale shader didn't load, so video gets one tap\n");

  GX2InitSampler(&sampler, GX2_TEX_CLAMP_MODE_CLAMP, GX2_TEX_XY_FILTER_MODE_LINEAR);
  quad = memalign(GX2_VERTEX_BUFFER_ALIGNMENT, QUAD_SIZE);
}

// A plane's texel size in texture coordinates and the last texel center inside the picture.
static void planeTexels(const GX2Texture* plane, float width, float height, float* out)
{
  out[0] = 1.0f / plane->surface.width;
  out[1] = 1.0f / plane->surface.height;
  out[2] = (width - 0.5f) * out[0];
  out[3] = (height - 0.5f) * out[1];
}

static void drawScreen(yuv_texture_t* tex, int width, int height, int drc)
{
  GX2ColorBuffer* buffer = drc ? WHBGfxGetDRCColourBuffer() : WHBGfxGetTVColourBuffer();
  float scaleX = (float) width / buffer->surface.width;
  float scaleY = (float) height / buffer->surface.height;
  float scale = scaleX > scaleY ? scaleX : scaleY;
  int averaged = downscale && downscaleLoaded && scale > DOWNSCALE_FROM;
  int now[3] = { width, height, (int) (scale * 100 + 0.5f) };
  if (memcmp(now, logged[drc], sizeof(now))) {
    memcpy(logged[drc], now, sizeof(now));
    OSReport("present: video %dx%d at %.2f:1 on the %s, %s\n", width, height, scale, drc ? "GamePad" : "TV",
      averaged ? "averaged over each pixel" : "one tap");
  }
  WHBGfxShaderGroup* shader = averaged ? &downscaleShader : &pictureShader;

  WHBGfxClearColor(0.0f, 0.0f, 0.0f, 1.0f);
  GX2SetPixelTexture(&tex->yTex, 0);
  GX2SetPixelTexture(&tex->uvTex, 1);
  GX2SetPixelSampler(&sampler, 0);
  GX2SetPixelSampler(&sampler, 1);
  GX2SetFetchShader(&shader->fetchShader);
  GX2SetVertexShader(shader->vertexShader);
  GX2SetPixelShader(shader->pixelShader);
  GX2SetPixelUniformReg(averaged ? downscaleRange : pictureRange, 4, bt709Range);
  GX2SetPixelUniformReg(averaged ? downscaleMatrix : pictureMatrix, 4, bt709Matrix);
  if (averaged) {
    float luma[4];
    float chroma[4];
    planeTexels(&tex->yTex, width, height, luma);
    planeTexels(&tex->uvTex, width / 2.0f, height / 2.0f, chroma);
    GX2SetPixelUniformReg(lumaTexelsRegister, 4, luma);
    GX2SetPixelUniformReg(chromaTexelsRegister, 4, chroma);
  }
  GX2SetAttribBuffer(0, QUAD_SIZE, QUAD_STRIDE, quad);
  GX2DrawEx(GX2_PRIMITIVE_MODE_QUADS, 4, 0, 1);
}

void wiiu_present_draw(yuv_texture_t* tex)
{
  wiiu_present_draw_picture(tex, tex->yTex.surface.width, tex->yTex.surface.height);
}

void wiiu_present_draw_picture(yuv_texture_t* tex, int width, int height)
{
  if (downscale < 0) {
    const char* value = getenv("VIDEO_DOWNSCALE");
    downscale = !value || strcmp(value, "0");
    OSReport("present: VIDEO_DOWNSCALE=%s, video drawn over %.1f:1 smaller %s\n", value ? value : "(unset)", DOWNSCALE_FROM,
      downscale ? "gets averaged over each pixel" : "gets one tap");
  }
  // Over the whole screen, reading the picture and not the rows the decoder pads it with.
  float u = (float) width / tex->yTex.surface.width;
  float v = (float) height / tex->yTex.surface.height;
  if (u != quadU || v != quadV) {
    const float corners[16] = { -1, 1, 0, 0, 1, 1, u, 0, 1, -1, u, v, -1, -1, 0, v };
    memcpy(quad, corners, sizeof(corners));
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, quad, QUAD_SIZE);
    quadU = u;
    quadV = v;
  }

  WHBGfxBeginRender();
  WHBGfxBeginRenderTV();
  drawScreen(tex, width, height, 0);
  WHBGfxFinishRenderTV();
  WHBGfxBeginRenderDRC();
  drawScreen(tex, width, height, 1);
  WHBGfxFinishRenderDRC();
  WHBGfxFinishRender();
}

void wiiu_present_fini(void)
{
  free(quad);
  WHBGfxFreeShaderGroup(&pictureShader);
  if (downscaleLoaded)
    WHBGfxFreeShaderGroup(&downscaleShader);
}

void wiiu_setup_renderstate(void)
{
  WHBGfxBeginRenderTV();
  GX2SetColorControl(GX2_LOGIC_OP_COPY, 0xFF, FALSE, TRUE);
  GX2SetBlendControl(GX2_RENDER_TARGET_0,
    GX2_BLEND_MODE_SRC_ALPHA, GX2_BLEND_MODE_INV_SRC_ALPHA,
    GX2_BLEND_COMBINE_MODE_ADD,
    TRUE,
    GX2_BLEND_MODE_ONE, GX2_BLEND_MODE_INV_SRC_ALPHA,
    GX2_BLEND_COMBINE_MODE_ADD
  );
  GX2SetDepthOnlyControl(FALSE, FALSE, GX2_COMPARE_FUNC_ALWAYS);
  WHBGfxBeginRenderDRC();
  GX2SetColorControl(GX2_LOGIC_OP_COPY, 0xFF, FALSE, TRUE);
  GX2SetBlendControl(GX2_RENDER_TARGET_0,
    GX2_BLEND_MODE_SRC_ALPHA, GX2_BLEND_MODE_INV_SRC_ALPHA,
    GX2_BLEND_COMBINE_MODE_ADD,
    TRUE,
    GX2_BLEND_MODE_ONE, GX2_BLEND_MODE_INV_SRC_ALPHA,
    GX2_BLEND_COMBINE_MODE_ADD
  );
  GX2SetDepthOnlyControl(FALSE, FALSE, GX2_COMPARE_FUNC_ALWAYS);
}
