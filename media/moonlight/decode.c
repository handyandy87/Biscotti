// From moonlight-wiiu by GaryOderNichts, src/wiiu/decode.c at commit 760e776193f9, GPL-3.0.
// moonlight-wiiu is a port of Moonlight Embedded, which is GPL-3.0 as well.
//
// Changed for the player: it takes Annex B access units from any source in place of Moonlight's
// decode units, the caller picks how many textures there are and which one a frame goes into, the
// bitstream buffer is as big as the caller's largest unit, since a Twitch 720p60 keyframe is about
// 117 KB and moonlight's buffer is 92 KB, errors go to the system log, and each unit carries a
// time that comes back with the picture the decoder puts out for it, since with B-frames that's
// a later call's picture and a different texture, and a hook hears each call into H264DEC and can
// hold back the ones that decode, for the app's release of the foreground.
//
// The memory is set aside once, in one block: the decoder's work memory, the textures for the
// largest pictures asked for, and the bitstream buffer. Every piece gets
// H264DECCheckMemSegmentation, and setups carve their textures out of it and give nothing back,
// so a heap the app has spread out never has to find 38.5 MB again. Only the NAL units that make a
// picture go into the bitstream buffer, which gets flushed out of the CPU's cache before the
// decoder reads it, and nothing here sends GX2 commands, since the decoder runs off GX2's core.

#include "decode.h"

#include <coreinit/cache.h>
#include <coreinit/debug.h>
#include <coreinit/time.h>
#include <gx2/utils.h>
#include <h264/decode.h>

#include <malloc.h>
#include <stdio.h>
#include <string.h>

// memory requirement for the maximum supported level (level 42)
#define H264_MEM_REQUIREMENT (0x2200000 + 0x3ff + 0x480000)
#define H264_MEM_ALIGNMENT 0x400
#define H264_FRAME_SIZE(w, h) (((w) * (h) * 3) >> 1)
#define H264_FRAME_PITCH(w) (((w) + 0xff) & ~0xff)
#define H264_FRAME_HEIGHT(h) (((h) + 0xf) & ~0xf)

#define MAX_BUFFERS 16
// Pieces of the block start on this, which covers the decoder's and GX2's alignment.
#define PIECE_ALIGNMENT 0x1000
#define ALIGN_UP(x, a) (((x) + (a) - 1) & ~((size_t)(a) - 1))
// Tries at a block that passes the segmentation check before giving up.
#define ALLOCATION_TRIES 4

static yuv_texture_t textures[MAX_BUFFERS];
static int numBuffers;

// The block and where its pieces are.
static char* block;
static size_t blockSize;
static void* decoder;
static char* textureMemory;
static size_t textureSlot;
static int reservedBuffers;
static char* decodebuffer;
static size_t decodebufferSize;
static int opened;
static int begun;
static int keepAllNals;
static int (*callHook)(int call);

// Pictures the decoder has put out that nobody has taken yet, oldest first.
#define MAX_OUTPUTS (MAX_BUFFERS * 2)
static int outputIndex[MAX_OUTPUTS];
static double outputTime[MAX_OUTPUTS];
static int outputCount;
static wiiu_decoder_output_info_t lastOutput;

void wiiu_decoder_last_output(wiiu_decoder_output_info_t* info) {
  *info = lastOutput;
}

static void frame_callback(H264DecodeOutput *output) {
  for (int i = 0; i < output->frameCount; i++) {
    H264DecodeResult* result = output->decodeResults[i];
    if (!result)
      continue;
    lastOutput.count++;
    lastOutput.status = result->status;
    lastOutput.width = result->width;
    lastOutput.height = result->height;
    lastOutput.nextLine = result->nextLine;
    for (int texture = 0; texture < numBuffers; texture++) {
      if (textures[texture].yTex.surface.image != result->framebuffer)
        continue;
      if (outputCount < MAX_OUTPUTS) {
        outputIndex[outputCount] = texture;
        outputTime[outputCount] = result->timestamp;
        outputCount++;
      }
      break;
    }
  }
}

// The texture pair for pictures of width by height, over memory the block already holds.
static void initYUVTextures(GX2Texture* yPlane, GX2Texture* uvPlane, uint32_t width, uint32_t height, void* memory)
{
  memset(yPlane, 0, sizeof(GX2Texture));
  memset(uvPlane, 0, sizeof(GX2Texture));

  // make sure the height is aligned properly for the output
  height = H264_FRAME_HEIGHT(height);

  // create Y texture
  yPlane->surface.dim = GX2_SURFACE_DIM_TEXTURE_2D;
  yPlane->surface.use = GX2_SURFACE_USE_TEXTURE;
  yPlane->surface.format = GX2_SURFACE_FORMAT_UNORM_R8;
  yPlane->surface.tileMode = GX2_TILE_MODE_LINEAR_ALIGNED;
  yPlane->surface.depth = 1;
  yPlane->surface.width = width;
  yPlane->surface.height = height;
  yPlane->surface.mipLevels = 1;
  yPlane->viewNumSlices = 1;
  yPlane->viewNumMips = 1;
  yPlane->compMap = GX2_COMP_MAP(GX2_SQ_SEL_R, GX2_SQ_SEL_0, GX2_SQ_SEL_0, GX2_SQ_SEL_1);
  GX2CalcSurfaceSizeAndAlignment(&yPlane->surface);
  GX2InitTextureRegs(yPlane);

  // create UV texture
  uvPlane->surface.dim = GX2_SURFACE_DIM_TEXTURE_2D;
  uvPlane->surface.use = GX2_SURFACE_USE_TEXTURE;
  uvPlane->surface.format = GX2_SURFACE_FORMAT_UNORM_R8_G8;
  uvPlane->surface.tileMode = GX2_TILE_MODE_LINEAR_ALIGNED;
  uvPlane->surface.depth = 1;
  uvPlane->surface.width = width / 2;
  uvPlane->surface.height = height / 2;
  uvPlane->surface.mipLevels = 1;
  uvPlane->viewNumSlices = 1;
  uvPlane->viewNumMips = 1;
  uvPlane->compMap = GX2_COMP_MAP(GX2_SQ_SEL_R, GX2_SQ_SEL_G, GX2_SQ_SEL_0, GX2_SQ_SEL_1);
  GX2CalcSurfaceSizeAndAlignment(&uvPlane->surface);
  GX2InitTextureRegs(uvPlane);

  yPlane->surface.image = memory;
  uvPlane->surface.image = (char*) yPlane->surface.image + yPlane->surface.imageSize;
}

static int checked(void* memory, size_t size, const char* what) {
  int res = H264DECCheckMemSegmentation(memory, size);
  if (res != 0)
    OSReport("h264_wiiu: %s at %p, %u bytes, fails the segmentation check 0x%07X\n", what, memory, (unsigned) size, res);
  return res == 0;
}

// A block of size bytes that passes the segmentation check. One that doesn't gets held while the
// next try goes elsewhere, and handed back after.
static char* allocateChecked(size_t size) {
  void* failed[ALLOCATION_TRIES] = { 0 };
  char* found = NULL;
  for (int attempt = 0; attempt < ALLOCATION_TRIES && !found; attempt++) {
    void* candidate = memalign(PIECE_ALIGNMENT, size);
    if (!candidate)
      break;
    if (H264DECCheckMemSegmentation(candidate, size) == 0)
      found = candidate;
    else {
      OSReport("h264_wiiu: a %u-byte block at %p fails the segmentation check, trying again\n", (unsigned) size, candidate);
      failed[attempt] = candidate;
    }
  }
  for (int attempt = 0; attempt < ALLOCATION_TRIES; attempt++)
    free(failed[attempt]);
  return found;
}

int wiiu_decoder_reserve(int maxWidth, int maxHeight, int buffers, size_t maxUnit) {
  if (block)
    return 0;
  if (buffers < 1 || buffers > MAX_BUFFERS) {
    OSReport("h264_wiiu: %d buffers, not between 1 and %d\n", buffers, MAX_BUFFERS);
    return -1;
  }
  size_t work = ALIGN_UP(H264_MEM_REQUIREMENT, PIECE_ALIGNMENT);
  size_t slot = ALIGN_UP(H264_FRAME_SIZE(H264_FRAME_PITCH(maxWidth), H264_FRAME_HEIGHT(maxHeight)), PIECE_ALIGNMENT);
  size_t bitstream = ALIGN_UP(maxUnit + 64, PIECE_ALIGNMENT);
  size_t size = work + slot * buffers + bitstream;
  block = allocateChecked(size);
  if (!block) {
    OSReport("h264_wiiu: no %u-byte block the decoder can use\n", (unsigned) size);
    return -1;
  }
  blockSize = size;
  decoder = block;
  textureMemory = block + work;
  textureSlot = slot;
  reservedBuffers = buffers;
  decodebuffer = textureMemory + slot * buffers;
  decodebufferSize = maxUnit;
  int pieces = checked(decoder, H264_MEM_REQUIREMENT, "the work memory") && checked(decodebuffer, maxUnit + 64, "the bitstream buffer");
  for (int i = 0; i < buffers && pieces; i++)
    pieces = checked(textureMemory + slot * i, slot, "a texture");
  if (!pieces) {
    wiiu_decoder_release();
    return -1;
  }
  // No line of the CPU's cache over the pictures or the bitstream may get written back later over
  // what the decoder put there.
  DCFlushRange(textureMemory, blockSize - work);
  OSReport("h264_wiiu: %u KiB for the decoder at %p\n", (unsigned) (size / 1024), block);
  return 0;
}

void wiiu_decoder_set_call_hook(int (*hook)(int call)) {
  callHook = hook;
}

// Tells the hook which call comes next. Returns 0 when it turned the call down.
static int calling(int call) {
  return !callHook || callHook(call);
}

static void called(void) {
  if (callHook)
    callHook(WIIU_DECODER_CALL_NONE);
}

// Milliseconds since a system time, for the teardown's log line.
static int elapsedMs(OSTime since) {
  return (int) OSTicksToMilliseconds(OSGetSystemTime() - since);
}

// Ends the decoder and forgets its pictures. The block stays. Logs one line with the milliseconds
// and result of each call it makes, and of the flush the caller ran first, when flushMs isn't
// negative, and of the whole teardown, counted from began. When the hook turns End or Close down
// the decoder stays begun or open for a later stop.
static void stop(int flushMs, int flushResult, OSTime began) {
  numBuffers = 0;
  outputCount = 0;
  if (!begun && !opened)
    return;
  int endMs = -1, endResult = 0, closeMs = -1, closeResult = 0;
  if (begun) {
    if (!calling(WIIU_DECODER_CALL_END)) {
      OSReport("h264_wiiu: decoder left begun, the end was turned down\n");
      return;
    }
    OSTime at = OSGetSystemTime();
    endResult = H264DECEnd(decoder);
    called();
    endMs = elapsedMs(at);
    begun = 0;
  }
  if (opened) {
    if (!calling(WIIU_DECODER_CALL_CLOSE)) {
      OSReport("h264_wiiu: decoder left open, the close was turned down\n");
      return;
    }
    OSTime at = OSGetSystemTime();
    closeResult = H264DECClose(decoder);
    called();
    closeMs = elapsedMs(at);
    opened = 0;
  }

  char flush[40] = "no flush";
  char end[40] = "no end";
  char closed[40] = "no close";
  if (flushMs >= 0)
    snprintf(flush, sizeof(flush), "flush %d ms rc 0x%x", flushMs, (unsigned) flushResult);
  if (endMs >= 0)
    snprintf(end, sizeof(end), "end %d ms rc 0x%x", endMs, (unsigned) endResult);
  if (closeMs >= 0)
    snprintf(closed, sizeof(closed), "close %d ms rc 0x%x", closeMs, (unsigned) closeResult);
  OSReport("h264_wiiu: decoder ended in %d ms: %s, %s, %s\n", elapsedMs(began), flush, end, closed);
}

void wiiu_decoder_release(void) {
  stop(-1, 0, OSGetSystemTime());
  free(block);
  block = NULL;
  blockSize = 0;
  decoder = NULL;
  textureMemory = NULL;
  decodebuffer = NULL;
  decodebufferSize = 0;
  reservedBuffers = 0;
}

int wiiu_decoder_setup(int width, int height, int buffers, size_t maxUnit) {
  memset(&lastOutput, 0, sizeof(lastOutput));
  if (!block && wiiu_decoder_reserve(width, height, buffers, maxUnit) != 0)
    return -1;
  // A picture fits when its bytes fit a texture's slot, whatever its shape, so a portrait picture
  // fits a block set aside for a landscape one of as many bytes.
  if (buffers < 1 || buffers > reservedBuffers || maxUnit > decodebufferSize || width < 1 || height < 1
      || (size_t) H264_FRAME_SIZE(H264_FRAME_PITCH(width), H264_FRAME_HEIGHT(height)) > textureSlot) {
    OSReport("h264_wiiu: %dx%d with %d buffers and %u-byte units is more than was set aside\n", width, height, buffers, (unsigned) maxUnit);
    return -1;
  }
  stop(-1, 0, OSGetSystemTime());
  if (begun || opened || !calling(WIIU_DECODER_CALL_SETUP))
    return -1;
  int res = H264DECInitParam(H264_MEM_REQUIREMENT, decoder);
  if (res != 0) {
    OSReport("h264_wiiu: Error initializing decoder 0x%07X\n", res);
    goto fail;
  }

  res = H264DECSetParam_FPTR_OUTPUT(decoder, frame_callback);
  if (res != 0) {
    OSReport("h264_wiiu: Error setting callback 0x%07X\n", res);
    goto fail;
  }

  res = H264DECSetParam_OUTPUT_PER_FRAME(decoder, 1);
  if (res != 0) {
    OSReport("h264_wiiu: Error setting OUTPUT_PER_FRAME 0x%07X\n", res);
    goto fail;
  }

  res = H264DECOpen(decoder);
  if (res != 0) {
    OSReport("h264_wiiu: Error opening decoder 0x%07X\n", res);
    goto fail;
  }
  opened = 1;

  res = H264DECBegin(decoder);
  if (res != 0) {
    OSReport("h264_wiiu: Error preparing decoder 0x%07X\n", res);
    goto fail;
  }
  begun = 1;
  called();

  for (int i = 0; i < buffers; i++)
    initYUVTextures(&textures[i].yTex, &textures[i].uvTex, width, height, textureMemory + textureSlot * i);
  numBuffers = buffers;
  outputCount = 0;
  return 0;

fail:
  lastOutput.setupError = res;
  called();
  stop(-1, 0, OSGetSystemTime());
  return -1;
}

void wiiu_decoder_cleanup(void) {
  if (!begun) {
    stop(-1, 0, OSGetSystemTime());
    return;
  }
  OSTime began = OSGetSystemTime();
  if (!calling(WIIU_DECODER_CALL_FLUSH)) {
    stop(-1, 0, began);
    return;
  }
  int flushResult = H264DECFlush(decoder);
  called();
  stop(elapsedMs(began), flushResult, began);
}

void wiiu_decoder_end(void) {
  stop(-1, 0, OSGetSystemTime());
}

int wiiu_decoder_active(void) {
  return begun || opened;
}

void wiiu_decoder_keep_all_nals(int keep) {
  keepAllNals = keep;
}

int wiiu_decoder_take_output(int* index, double* timestamp) {
  if (!outputCount)
    return 0;
  *index = outputIndex[0];
  *timestamp = outputTime[0];
  outputCount--;
  memmove(outputIndex, outputIndex + 1, outputCount * sizeof(outputIndex[0]));
  memmove(outputTime, outputTime + 1, outputCount * sizeof(outputTime[0]));
  return 1;
}

void wiiu_decoder_flush(void) {
  if (!calling(WIIU_DECODER_CALL_FLUSH))
    return;
  H264DECFlush(decoder);
  called();
}

yuv_texture_t* wiiu_decoder_texture(int index) {
  return index >= 0 && index < numBuffers ? &textures[index] : NULL;
}

// Where the next start code at or after at begins, counting a zero byte in front of 00 00 01, or
// length when there's none.
static size_t nextStartCode(const uint8_t* unit, size_t length, size_t at) {
  for (size_t i = at; i + 3 <= length; i++) {
    if (unit[i] == 0 && unit[i + 1] == 0 && unit[i + 2] == 1)
      return i > at && unit[i - 1] == 0 ? i - 1 : i;
  }
  return length;
}

// Copies the NAL units of an Annex B unit that make its picture, start codes and all: coded
// slices, SPS and PPS. Access unit delimiters, SEI, filler and end markers stay out. Returns the
// bytes copied, which are never more than came in.
static size_t copyPictureNals(uint8_t* out, const uint8_t* unit, size_t length) {
  size_t written = 0;
  size_t start = nextStartCode(unit, length, 0);
  while (start < length) {
    size_t header = start + (unit[start + 2] == 1 ? 3 : 4);
    size_t end = header < length ? nextStartCode(unit, length, header) : length;
    int type = header < length ? unit[header] & 0x1f : 0;
    if ((type >= 1 && type <= 5) || type == 7 || type == 8) {
      memcpy(out + written, unit + start, end - start);
      written += end - start;
    }
    start = end;
  }
  return written;
}

// The class in an Execute result's high bits. The low byte is 0x80 with the percent of the picture
// decoded, so 0x10000E4 is a generic error after all of it.
static const char* errorClass(int res) {
  switch ((res >> 16) & 0xffff) {
  case 0x100:
    return "a generic error";
  case 0x101:
    return "an invalid parameter";
  case 0x102:
    return "out of memory";
  default:
    return "an unknown class of error";
  }
}

int wiiu_decoder_decode(const uint8_t* unit, size_t length, int index, double timestamp) {
  if (length > decodebufferSize) {
    OSReport("h264_wiiu: Video decode buffer too small\n");
    return -1;
  }
  if (index < 0 || index >= numBuffers)
    return -1;

  if (keepAllNals) {
    memcpy(decodebuffer, unit, length);
  } else {
    length = copyPictureNals((uint8_t*) decodebuffer, unit, length);
    if (!length)
      return WIIU_DECODER_NO_PICTURE;
  }
  DCFlushRange(decodebuffer, length);

  if (!calling(WIIU_DECODER_CALL_SET_BITSTREAM))
    return WIIU_DECODER_NOT_NOW;
  int res = H264DECSetBitstream(decoder, (uint8_t*) decodebuffer, length, timestamp);
  called();
  if (res != 0) {
    OSReport("h264_wiiu: Error setting bitstream 0x%07X\n", res);
    return res;
  }

  if (!calling(WIIU_DECODER_CALL_EXECUTE))
    return WIIU_DECODER_NOT_NOW;
  res = H264DECExecute(decoder, textures[index].yTex.surface.image);
  called();
  if ((res & ~0xff) != 0) {
    OSReport("h264_wiiu: Error decoding frame 0x%07X\n", res);
    OSReport("h264_wiiu: that's %s, %u%% of the picture decoded\n", errorClass(res), (unsigned) (res & 0x7f));
    return res;
  }

  return 0;
}
