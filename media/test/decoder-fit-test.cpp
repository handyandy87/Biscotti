// Mac checks for DecoderFit.h: which pictures fit the block HardwareH264 sets aside, on the
// landscape sizes that played before and on a Reddit post's portrait ladder.

#include "DecoderFit.h"

#include <cstdio>
#include <string>

using namespace Media;

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

// HardwareH264's block: 1080p pictures, 10 textures, 2 MiB units.
const DecoderBlock kBlock { 1920, 1088, 10, 2 * 1024 * 1024 };

struct Row {
    uint32_t width;
    uint32_t height;
    size_t bytes;
    bool fits;
};

void table()
{
    printf("fit table, one slot is %zu bytes\n", decoderSlotBytes(kBlock));
    check(decoderSlotBytes(kBlock) == 3342336, "the slot is 2048 x 1088 x 1.5 bytes");
    const Row rows[] = {
        // Landscape, every one of which fit before.
        { 1920, 1080, 3342336, true },
        { 1920, 1088, 3342336, true },
        { 1600, 900, 2451456, true },
        { 1280, 720, 1382400, true },
        { 852, 480, 737280, true },
        { 640, 360, 423936, true },
        // Reddit's portrait ladder.
        { 220, 392, 153600, true },
        { 270, 480, 368640, true },
        { 360, 640, 491520, true },
        { 480, 854, 663552, true },
        { 640, 1138, 1327104, true },
        { 720, 1280, 1474560, true },
        // Past the block.
        { 1080, 1920, 3686400, false },
        { 2560, 1440, 5529600, false },
        { 3840, 2160, 12441600, false },
    };
    for (auto& row : rows) {
        std::string over = decoderFitOver(row.width, row.height, 10, 2 * 1024 * 1024, kBlock);
        char what[160];
        snprintf(what, sizeof(what), "%ux%u: %zu bytes, %s%s%s", row.width, row.height, decoderPictureBytes(row.width, row.height),
            row.fits ? "fits" : "doesn't fit", over.empty() ? "" : ", ", over.c_str());
        check(decoderPictureBytes(row.width, row.height) == row.bytes && over.empty() == row.fits, what);
    }
    // The old rule refused anything over 1920 wide or 1088 tall. Every picture it let through
    // still fits, and past it a picture fits exactly when its bytes fit a slot.
    unsigned lost = 0;
    unsigned wrong = 0;
    unsigned gained = 0;
    for (uint32_t width = 16; width <= 3840; width += 8) {
        for (uint32_t height = 16; height <= 2160; height += 8) {
            bool old = width <= 1920 && height <= 1088;
            bool now = decoderFitOver(width, height, 10, 2 * 1024 * 1024, kBlock).empty();
            if (old && !now)
                ++lost;
            if (now != (decoderPictureBytes(width, height) <= decoderSlotBytes(kBlock)))
                ++wrong;
            if (!old && now)
                ++gained;
        }
    }
    printf("  %u sizes on an 8-pixel grid fit now that didn't\n", gained);
    check(lost == 0, "every size the old rule let through still fits");
    check(wrong == 0, "a size fits exactly when its bytes fit a slot");
}

void otherLimits()
{
    printf("other limits\n");
    check(decoderFitOver(1280, 720, 11, 1024, kBlock) == "needs 11 textures, 10 set aside", "more textures than set aside");
    check(decoderFitOver(1280, 720, 10, 3 * 1024 * 1024, kBlock) == "needs 3145728-byte units, 2097152 set aside",
        "a larger unit than set aside");
    check(decoderFitOver(1080, 1920, 10, 1024, kBlock) == "needs 3600 KiB a picture, 3264 KiB set aside", "the reason for 1080x1920");
}

void hugePictures()
{
    printf("huge pictures\n");
    // 4294967295 square rounds to 2^32 by 2^32, whose bytes wrap a 64-bit size_t to 0 the way
    // 65536 square wraps a 32-bit one.
    check(decoderPictureBytes(0xffffffffu, 0xffffffffu) == SIZE_MAX, "a picture past size_t counts as SIZE_MAX");
    check(!decoderFitOver(0xffffffffu, 0xffffffffu, 10, 1024, kBlock).empty(), "a picture past size_t doesn't fit");
    check(!decoderFitOver(65536, 65536, 10, 1024, kBlock).empty(), "65536x65536 doesn't fit");
    DecoderBlock huge { 0xffffffffu, 0xffffffffu, 10, 1024 };
    check(decoderSlotBytes(huge) >= decoderPictureBytes(1920, 1088), "a slot past size_t doesn't wrap small");
    check(kHardwareDecoderBlock.width == kBlock.width && kHardwareDecoderBlock.height == kBlock.height
            && kHardwareDecoderBlock.textures == kBlock.textures && kHardwareDecoderBlock.maxUnit == kBlock.maxUnit,
        "the console's block is the one the table checks");
}

} // namespace

int main()
{
    table();
    otherLimits();
    hugePictures();
    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
