// MPEG-2 video as coded: the picture size a sequence header says, and what a picture header says
// about its picture, so the player can leave out a B picture before the decoder sees it.

#pragma once

#include "PictureKind.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace Media::Mpeg2 {

// The size in the first sequence header, with its extension's two high bits when one follows.
bool pictureSizeIn(const uint8_t* data, size_t size, uint32_t& width, uint32_t& height);

// The chroma format of the first sequence header: 1 for 4:2:0, 2 for 4:2:2, 3 for 4:4:4, or 0 when
// there's no sequence header. One with no extension is MPEG-1, which is 4:2:0.
int chromaFormatIn(const uint8_t* data, size_t size);

// The first picture header's type, 'I', 'P', 'B' or 'D', with reference false for a B picture,
// which nothing is predicted from.
PictureKind pictureKind(const uint8_t* data, size_t size);

// Where the first picture in some bytes begins: at is the offset of the start code of its sequence,
// GOP or picture header, whichever comes first, or size when no picture header follows. gop says
// a GOP header comes before it, and temporalReference is the picture's place in its GOP in the
// order they're shown. Both fields of a frame have the same one.
struct PictureStart {
    size_t at { 0 };
    bool gop { false };
    int temporalReference { -1 };
};
PictureStart pictureStartIn(const uint8_t* data, size_t size);

// Ticks of timescale between frames at the frame rate the first sequence header says, or 0.
uint32_t framePeriodIn(const uint8_t* data, size_t size, uint32_t timescale);

// The first sequence header's bytes with the extensions after it, start code included, or none.
// A decoder that starts on an I picture needs these in front of it.
std::vector<uint8_t> sequenceHeaderIn(const uint8_t* data, size_t size);

} // namespace Media::Mpeg2
