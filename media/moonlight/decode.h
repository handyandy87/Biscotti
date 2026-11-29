// The console's hardware H.264 decoder, set up the way moonlight-wiiu sets it up, decoding Annex
// B access units into pairs of GX2 textures: Y as R8, UV as R8G8, the layout H264DEC writes.
// decode.c has where the code came from and what changed.

#pragma once

#include <gx2/texture.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  GX2Texture yTex;
  GX2Texture uvTex;
} yuv_texture_t;

// Sets the decoder's memory aside, once, for pictures of up to maxWidth by maxHeight, buffers
// textures to decode into, and access units of up to maxUnit bytes: all of it in one block that
// passes H264DEC's segmentation check. Early, while the heap is still in one piece, is best.
// Returns 0, or -1 with the reason logged. The memory stays until wiiu_decoder_release().
int wiiu_decoder_reserve(int maxWidth, int maxHeight, int buffers, size_t maxUnit);
void wiiu_decoder_release(void);

// For frames of width by height, with buffers textures to decode into and room for an access unit
// of up to maxUnit bytes, all within what wiiu_decoder_reserve() set aside, or set aside now for
// exactly that when nothing was. A picture is within it when its bytes fit the largest picture's,
// whatever its shape. Returns 0, or -1 with the reason logged. Cleanup ends the
// decoder and keeps its memory for the next setup.
int wiiu_decoder_setup(int width, int height, int buffers, size_t maxUnit);
void wiiu_decoder_cleanup(void);
// Like cleanup, without the flush first, for a decoder a release gave up waiting on.
void wiiu_decoder_end(void);
// Whether a decoder is open, begun or both, which is so after a setup and after a cleanup the call
// hook kept from ending it.
int wiiu_decoder_active(void);

yuv_texture_t* wiiu_decoder_texture(int index);

// Decodes one access unit into texture index, tagged with timestamp. Only the unit's slices, SPS
// and PPS go to the decoder. Returns 0, WIIU_DECODER_NO_PICTURE when the unit has none of those
// and the texture stays free, WIIU_DECODER_NOT_NOW when the call hook turned it down, or the
// decoder's error code.
#define WIIU_DECODER_NO_PICTURE (-2)
int wiiu_decoder_decode(const uint8_t* unit, size_t length, int index, double timestamp);

// With keep nonzero, units go to the decoder whole, delimiters and SEI included, for checking
// whether those are what it can't take.
void wiiu_decoder_keep_all_nals(int keep);

// The next picture the decoder put out: the texture it's in and the timestamp of the unit it
// came from. Pictures come out in display order, which with B-frames isn't the order the units
// went in, so a texture stays the decoder's until it comes out here. Returns 0 when there's none.
int wiiu_decoder_take_output(int* index, double* timestamp);

// What the decoder said since the last setup began: the error code of the H264DEC call that failed
// setup (0 when setup failed before a call, or didn't fail), the count of pictures put out, and the
// last one's status, size and row pitch in bytes, as H264DecodeResult has them.
typedef struct {
  int setupError;
  unsigned count;
  int status;
  int width;
  int height;
  int nextLine;
} wiiu_decoder_output_info_t;
void wiiu_decoder_last_output(wiiu_decoder_output_info_t* info);
// Puts out every picture still held back for reordering, at the end of a stream. Decoding more
// after it takes a cleanup and a new setup.
void wiiu_decoder_flush(void);

// The calls into H264DEC, as the hook below hears them. Setup covers InitParam, SetParam, Open and
// Begin.
enum {
  WIIU_DECODER_CALL_NONE,
  WIIU_DECODER_CALL_SETUP,
  WIIU_DECODER_CALL_SET_BITSTREAM,
  WIIU_DECODER_CALL_EXECUTE,
  WIIU_DECODER_CALL_FLUSH,
  WIIU_DECODER_CALL_END,
  WIIU_DECODER_CALL_CLOSE,
};

// What decode returns when the hook turned its call down.
#define WIIU_DECODER_NOT_NOW (-3)

// Called on the calling thread before each call into H264DEC with which one it is, and after it
// with WIIU_DECODER_CALL_NONE. A 0 back skips that call and the rest of what it's part of: setup
// returns -1, decode WIIU_DECODER_NOT_NOW, a flush does nothing, a cleanup goes on without its
// flush, and a turned down End or Close leaves the decoder active for the next setup or cleanup to
// end. Null for none.
void wiiu_decoder_set_call_hook(int (*hook)(int call));

#ifdef __cplusplus
}
#endif
