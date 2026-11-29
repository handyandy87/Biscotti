/*
 * The picture a post carries, made from a PNG: the page's canvas can only encode PNG and the post
 * screen takes only JPEG, so the engine decodes the page's 800x450 PNG and encodes it as a baseline
 * JPEG, 8-bit YCbCr with 4:2:0 sampling. Plain C++ but for the PNG decoder, which is cairo on the
 * console and whatever the test hands in elsewhere.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace Biscotti {
namespace Community {

// A decoded picture as cairo keeps one: a 32-bit native-endian ARGB word per pixel, alpha
// premultiplied, rows `width` words apart.
struct Pixels {
    unsigned width { 0 };
    unsigned height { 0 };
    std::vector<uint32_t> argb;
};

// False for bytes that aren't a PNG it can decode.
using PngDecoder = bool (*)(const uint8_t* bytes, size_t size, Pixels&);
// cairo's PNG reader on the console, nullptr elsewhere. RGB24 surfaces count as opaque.
PngDecoder systemPngDecoder();

// Starts with the PNG signature.
bool isPng(const uint8_t* bytes, size_t size);
// The width and height from a PNG's IHDR, which has to be its first chunk.
bool pngSize(const uint8_t* bytes, size_t size, unsigned& width, unsigned& height);

// Baseline JPEG of the pixels at an IJG-style quality from 1 to 100, over opaque black. Width and
// height from 1 to 65535. Same pixels and quality give the same bytes.
bool encodeJpeg(const Pixels&, int quality, std::vector<uint8_t>& out);

// The largest a PNG may be when it comes in: an 800x450 picture stored with no compression at all
// is about 1.4 MiB.
constexpr size_t kPngCap = 2 * 1024 * 1024;
// What a chip's JPEG aims under, below the field's 256 KiB cap.
constexpr size_t kChipTarget = 200 * 1024;
// The qualities tried, best first, stopping at the first that fits.
constexpr int kChipQualityFirst = 85;
constexpr int kChipQualityStep = 10;
constexpr int kChipQualityLast = 25;

enum class ChipStatus {
    Converted,
    // No PNG decoder on this platform.
    NoDecoder,
    // Not a PNG the decoder could read.
    BadPng,
    // Not 800x450.
    WrongSize,
    // Over kChipTarget at the lowest quality.
    OverCap,
    // The encoder's JPEG failed chipJpegOk.
    BadJpeg,
};

struct Chip {
    ChipStatus status { ChipStatus::BadPng };
    std::vector<uint8_t> jpeg;
    int quality { 0 };
    unsigned width { 0 };
    unsigned height { 0 };
};

// Decodes the PNG and encodes the largest quality whose JPEG fits under `target`. Every buffer it
// makes on the way is gone when it returns, but the JPEG.
Chip chipToJpeg(const uint8_t* png, size_t size, PngDecoder, size_t target = kChipTarget);
// "converted", "no PNG decoder", "not a PNG it can read", "not 800x450", "over 200 KiB at the
// lowest quality" or "encoder's JPEG failed the probe", for the log.
const char* chipStatusNote(ChipStatus);

} // namespace Community
} // namespace Biscotti
