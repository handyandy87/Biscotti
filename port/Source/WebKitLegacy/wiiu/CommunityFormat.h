/*
 * The formats a Miiverse post's attachments take, checked or built in plain C++: a JPEG header
 * probe, the screenshot and thumbnail pairs the Post App takes, search key and feeling limits, the
 * memo and stamp TGAs, and the EXTB archive stamps travel in. Nothing here encodes a JPEG or links
 * zlib; the archive builder takes its compressor from the caller.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace Biscotti {
namespace Community {

struct JpegInfo {
    unsigned width { 0 };
    unsigned height { 0 };
    unsigned precision { 0 };
    unsigned components { 0 };
    bool progressive { false };
};

enum class JpegProbe {
    Ok,
    // No FFD8 start marker, so a PNG, BMP, TGA or anything else.
    NotJpeg,
    // A segment runs past the end, or the bytes end before a frame header.
    Truncated,
    // A marker where one can't be, or a scan before any frame header.
    Malformed,
    // A frame type other than baseline (SOF0) or progressive (SOF2).
    FrameType,
    // Not 8 bits per sample.
    Precision,
    // Not 1 or 3 components, so CMYK and YCCK too.
    Components,
    // A zero width or height.
    ZeroSize,
};

// Reads markers up to the first frame header, every read inside `size`. A structural check: it
// doesn't decode the entropy data, so a JPEG that passes can still fail to decode.
JpegProbe probeJpeg(const uint8_t* bytes, size_t size, JpegInfo&);
const char* jpegProbeNote(JpegProbe);

// The width and height of a JPEG probeJpeg takes.
bool jpegSize(const uint8_t* bytes, size_t size, unsigned& width, unsigned& height);

// The Post App's screenshot limits: encoded bytes, not base64 length.
constexpr size_t kScreenshotTotalCap = 524288;
constexpr size_t kThumbnailCap = 131072;

// The thumbnail size that goes with a main picture: 800x450 takes 171x96, 400x240 171x103 and
// 320x240 171x128. False for any other main size.
bool thumbnailDimensions(unsigned mainWidth, unsigned mainHeight, unsigned& thumbnailWidth, unsigned& thumbnailHeight);
// Main from 1 to kScreenshotTotalCap, thumbnail up to kThumbnailCap (0 for none), both together up
// to kScreenshotTotalCap.
bool screenshotByteSizes(size_t mainBytes, size_t thumbnailBytes);

enum class AttachmentStatus {
    Ok,
    Empty,
    ThumbnailWithoutMain,
    MainBytes,
    ThumbnailBytes,
    TotalBytes,
    MainNotJpeg,
    ThumbnailNotJpeg,
    MainDimensions,
    ThumbnailDimensions,
};
const char* attachmentStatusNote(AttachmentStatus);

// Borrowed views of a checked main picture and optional thumbnail. Nothing is copied; the bytes
// have to stay put until the setter call.
struct ScreenshotAttachments {
    const uint8_t* main { nullptr };
    size_t mainSize { 0 };
    const uint8_t* thumbnail { nullptr };
    size_t thumbnailSize { 0 };
    JpegInfo mainInfo;
    JpegInfo thumbnailInfo;
};

// A null pointer or a zero size counts as not given.
AttachmentStatus buildScreenshotAttachments(const uint8_t* main, size_t mainSize, const uint8_t* thumbnail, size_t thumbnailSize,
    ScreenshotAttachments&);

// SetExternalImageData(param, image, size) and its four-argument form with the thumbnail. The
// four-argument one answers 0xC1106600 when exactly one of its two pointers is null.
using SetImage = uint32_t (*)(void*, const uint8_t*, uint32_t);
using SetImagePair = uint32_t (*)(void*, const uint8_t*, uint32_t, const uint8_t*, uint32_t);

struct SetterCall {
    // The setter the attachments need isn't there, so nothing was called.
    bool missing { false };
    uint32_t code { 0 };
};

// The one-image setter when there's no thumbnail and the pair setter when there is. A thumbnail
// with no pair setter is missing, never sent as one image.
SetterCall setScreenshot(void* param, const ScreenshotAttachments&, SetImage, SetImagePair);

// What the post screen's own encoder must have made for a chip: a baseline 8-bit 3-component
// 800x450 JPEG that buildScreenshotAttachments takes on its own.
bool chipJpegOk(const uint8_t* bytes, size_t size);

// SetSearchKey takes slots 0 to 4, each up to 50 UTF-16 units without the terminator.
constexpr unsigned kSearchKeySlots = 5;
constexpr size_t kSearchKeyUnits = 50;
bool searchKeyOk(unsigned slot, size_t units);
// Feelings 0 to 5. SetFeeling stores any byte, but the service's own data only has these.
constexpr unsigned kFeelingMax = 5;
bool feelingOk(unsigned feeling);

// TGA, uncompressed true color, 32 bits per pixel, 8 alpha bits, rows bottom up: the header's 18
// bytes are fixed but for the width and height.
constexpr size_t kTgaHeader = 18;
// The footer the library takes past the pixels and never needs.
constexpr size_t kTgaFooterSlack = 26;
constexpr unsigned kMemoWidth = 320;
constexpr unsigned kMemoHeight = 120;
constexpr size_t kMemoBytes = kTgaHeader + kMemoWidth * kMemoHeight * 4;
constexpr unsigned kStampSmall = 100;
constexpr unsigned kStampLarge = 200;
constexpr unsigned kStampMax = 100;

// A memo from top-down RGBA bytes, 320x120, as exactly kMemoBytes with no footer. The pixels go out
// BGRA bottom up, which is TGA's usual order; nothing has drawn one on the console yet.
bool buildMemoTga(const uint8_t* rgba, size_t size, std::vector<uint8_t>& out);
// The library's memo check: the exact header and kMemoBytes to kMemoBytes + 26.
bool memoTgaOk(const uint8_t* bytes, size_t size);
// A stamp from top-down RGBA bytes, `side` 100 or 200, with no footer.
bool buildStampTga(unsigned side, const uint8_t* rgba, size_t size, std::vector<uint8_t>& out);
// 32 bits per pixel, 100x100 or 200x200, and the length that goes with it, up to 26 more.
bool stampTgaOk(const uint8_t* bytes, size_t size);

// An EXTB archive, the stamps a post carries: "EXTB", a big-endian entry count at +4, then records
// from +8, each a big-endian type, compressed length C, uncompressed length, the zlib stream and
// three spare bytes, so the next starts C + 15 on. Only type 0, stamps, is defined. On the console
// SetWork and AddStampData build this inside the library; this one is for the Mac and tools.
constexpr size_t kExtbCapacity = 0x100000;
// A zlib stream (with its header) of the bytes, or false.
using Compress = bool (*)(const uint8_t* bytes, size_t size, std::vector<uint8_t>& out);
// Exactly `rawSize` bytes back from a zlib stream, or false.
using Inflate = bool (*)(const uint8_t* bytes, size_t size, size_t rawSize, std::vector<uint8_t>& out);

struct ExtbEntry {
    uint32_t type { 0 };
    std::vector<uint8_t> bytes;
};

// Every stamp has to pass stampTgaOk, at most kStampMax of them, and the archive has to fit in
// `capacity`. The output is the used length, not padded out to the capacity.
bool buildExtb(const std::vector<std::vector<uint8_t>>& stamps, Compress, std::vector<uint8_t>& out, size_t capacity = kExtbCapacity);
// Walks the records the way the library does and inflates each one.
bool readExtb(const uint8_t* bytes, size_t size, Inflate, std::vector<ExtbEntry>& out);

} // namespace Community
} // namespace Biscotti
