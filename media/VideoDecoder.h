// What FfmpegBackend decodes video through: the console's H.264 decoder or a software one. The
// calls are HardwareH264's lease's. The player hands each unit a picture slot out of the ones setup
// asked for, and a slot comes back from takeOutput() with its picture's time, in the order the
// pictures are shown, possibly units later. A slot the unit made no picture in goes back at once.
// Every call past setup comes from one thread at a time, and picture() from the screen's thread
// while the player's lock keeps the others out.

#pragma once

#include "PictureKind.h"
#include "VodReader.h"
#include "moonlight/decode.h"

#include <cstddef>
#include <vector>

namespace Present {
struct VideoFrame;
}

namespace Media {

class VideoDecoder {
public:
    virtual ~VideoDecoder() = default;

    // For pictures of width by height in slots slots, and units up to maxUnit bytes. Ends the last
    // setup first. 0, or -1 when it can't.
    virtual int setup(int width, int height, int slots, size_t maxUnit) = 0;
    virtual void cleanup() = 0;
    // decode.h's codes: 0 with slot taken, WIIU_DECODER_NO_PICTURE with slot given back, and
    // anything else for a failure, which leaves the decoder needing a new setup.
    virtual int decode(const VodReader::Unit&, int slot) = 0;
    // The next picture out, 1 with its slot and time, or 0 for none yet.
    virtual int takeOutput(int* slot, double* time) = 0;
    // No more units: the pictures held back to reorder come out.
    virtual void flush() = 0;
    // Points frame's planes at slot's picture, which stays as it is until the slot goes back into
    // decode(). False when there's no picture there.
    virtual bool picture(int slot, Present::VideoFrame&) = 0;
    // The player left a unit out before it went in. Returns what the unit's picture was, when the
    // decoder knows without decoding it.
    virtual PictureKind leftOut(const VodReader::Unit&) { return { }; }
    // Decodes on the CPU, which then wants its core to itself.
    virtual bool software() const { return false; }
    // Why the stream can't play at all, once decode() has failed because of it, or null.
    virtual const char* refused() const { return nullptr; }
    // For a jump to a keyframe: drops the pictures held back and what later ones are predicted
    // from, and adds the slots they had to given. A decoder that starts clean at every keyframe
    // has nothing to do.
    virtual void reset(std::vector<int>&) { }
};

} // namespace Media
