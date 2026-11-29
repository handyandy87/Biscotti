// Whether pictures fit the block set aside for the hardware decoder. decode.c carves the block
// into one slot a texture, each the size of the largest picture it was set aside for, so a picture
// fits when its bytes fit a slot: NV12, rows 256-byte aligned, the height rounded up to 16, the
// same sums as decode.c's H264_FRAME_PITCH and H264_FRAME_HEIGHT. A tall picture fits a block set
// aside for a wide one as long as it has the bytes, since the slot doesn't care about the shape.

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

namespace Media {

struct DecoderBlock {
    uint32_t width { 0 };
    uint32_t height { 0 };
    int textures { 0 };
    size_t maxUnit { 0 };
};

// What the console's block is set aside for: 1080p pictures, the textures a player decodes ahead
// into plus the ones the decoder holds back to reorder, and access units the size of a 1080p
// keyframe with room to spare.
constexpr DecoderBlock kHardwareDecoderBlock { 1920, 1088, 10, 2 * 1024 * 1024 };

// The bytes of one picture's Y and UV planes as the decoder writes them, or SIZE_MAX when that
// doesn't fit a size_t, so a huge picture never wraps into one that fits.
inline size_t decoderPictureBytes(uint32_t width, uint32_t height)
{
    uint64_t pitch = (static_cast<uint64_t>(width) + 0xff) & ~static_cast<uint64_t>(0xff);
    uint64_t rows = (static_cast<uint64_t>(height) + 0xf) & ~static_cast<uint64_t>(0xf);
    if (rows && pitch > UINT64_MAX / 3 / rows)
        return SIZE_MAX;
    uint64_t bytes = pitch * rows * 3 / 2;
    return bytes > SIZE_MAX ? SIZE_MAX : static_cast<size_t>(bytes);
}

// One texture's slot in the block, aligned to 4 KiB the way decode.c lays the pieces out.
inline size_t decoderSlotBytes(const DecoderBlock& block)
{
    size_t picture = decoderPictureBytes(block.width, block.height);
    if (picture > SIZE_MAX - 0xfff)
        return SIZE_MAX & ~static_cast<size_t>(0xfff);
    return (picture + 0xfff) & ~static_cast<size_t>(0xfff);
}

// Empty when width by height pictures, with textures of them and units of up to maxUnit bytes,
// fit the block, else what's over: "needs 3600 KiB a picture, 3264 KiB set aside".
inline std::string decoderFitOver(uint32_t width, uint32_t height, int textures, size_t maxUnit, const DecoderBlock& block)
{
    char text[96];
    size_t picture = decoderPictureBytes(width, height);
    size_t slot = decoderSlotBytes(block);
    if (picture > slot) {
        snprintf(text, sizeof(text), "needs %u KiB a picture, %u KiB set aside", static_cast<unsigned>(picture / 1024 + (picture % 1024 != 0)),
            static_cast<unsigned>(slot / 1024));
        return text;
    }
    if (textures > block.textures) {
        snprintf(text, sizeof(text), "needs %d textures, %d set aside", textures, block.textures);
        return text;
    }
    if (maxUnit > block.maxUnit) {
        snprintf(text, sizeof(text), "needs %u-byte units, %u set aside", static_cast<unsigned>(maxUnit),
            static_cast<unsigned>(block.maxUnit));
        return text;
    }
    return std::string();
}

} // namespace Media
