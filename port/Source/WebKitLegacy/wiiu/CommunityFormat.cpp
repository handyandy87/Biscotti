#include "CommunityFormat.h"

#include <cstring>
#include <utility>

namespace Biscotti {
namespace Community {

namespace {

uint32_t readBe32(const uint8_t* at)
{
    return static_cast<uint32_t>(at[0]) << 24 | static_cast<uint32_t>(at[1]) << 16 | static_cast<uint32_t>(at[2]) << 8 | at[3];
}

void putBe32(std::vector<uint8_t>& out, uint32_t value)
{
    out.push_back(static_cast<uint8_t>(value >> 24));
    out.push_back(static_cast<uint8_t>(value >> 16));
    out.push_back(static_cast<uint8_t>(value >> 8));
    out.push_back(static_cast<uint8_t>(value));
}

void tgaHeader(unsigned width, unsigned height, std::vector<uint8_t>& out)
{
    const uint8_t header[kTgaHeader] = { 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        static_cast<uint8_t>(width), static_cast<uint8_t>(width >> 8), static_cast<uint8_t>(height), static_cast<uint8_t>(height >> 8), 32, 8 };
    out.assign(header, header + kTgaHeader);
}

// Top-down RGBA in, BGRA bottom up after the header.
bool buildTga(unsigned width, unsigned height, const uint8_t* rgba, size_t size, std::vector<uint8_t>& out)
{
    size_t row = static_cast<size_t>(width) * 4;
    if (!rgba || size != row * height)
        return false;
    tgaHeader(width, height, out);
    out.resize(kTgaHeader + size);
    uint8_t* to = out.data() + kTgaHeader;
    for (unsigned y = 0; y < height; ++y) {
        const uint8_t* from = rgba + (height - 1 - y) * row;
        for (unsigned x = 0; x < width; ++x, from += 4, to += 4) {
            to[0] = from[2];
            to[1] = from[1];
            to[2] = from[0];
            to[3] = from[3];
        }
    }
    return true;
}

} // namespace

JpegProbe probeJpeg(const uint8_t* bytes, size_t size, JpegInfo& info)
{
    info = { };
    if (!bytes || size < 2 || bytes[0] != 0xff || bytes[1] != 0xd8)
        return JpegProbe::NotJpeg;
    size_t at = 2;
    for (;;) {
        if (at + 2 > size)
            return JpegProbe::Truncated;
        if (bytes[at] != 0xff)
            return JpegProbe::Malformed;
        uint8_t marker = bytes[at + 1];
        // Fill bytes before a marker.
        if (marker == 0xff) {
            ++at;
            continue;
        }
        // The markers that stand alone: TEM and RST0 to RST7.
        if (marker == 0x01 || (marker >= 0xd0 && marker <= 0xd7)) {
            at += 2;
            continue;
        }
        // A second SOI, an EOI, or a scan before the frame header.
        if (marker == 0x00 || marker == 0xd8 || marker == 0xd9 || marker == 0xda)
            return JpegProbe::Malformed;
        if (at + 4 > size)
            return JpegProbe::Truncated;
        size_t length = static_cast<size_t>(bytes[at + 2]) << 8 | bytes[at + 3];
        if (length < 2)
            return JpegProbe::Malformed;
        if (length > size - at - 2)
            return JpegProbe::Truncated;
        // SOF0 to SOF15, less DHT (C4), JPG (C8) and DAC (CC).
        if (marker >= 0xc0 && marker <= 0xcf && marker != 0xc4 && marker != 0xc8 && marker != 0xcc) {
            if (marker != 0xc0 && marker != 0xc2)
                return JpegProbe::FrameType;
            if (length < 8)
                return JpegProbe::Malformed;
            const uint8_t* frame = bytes + at + 4;
            info.precision = frame[0];
            info.height = static_cast<unsigned>(frame[1]) << 8 | frame[2];
            info.width = static_cast<unsigned>(frame[3]) << 8 | frame[4];
            info.components = frame[5];
            info.progressive = marker == 0xc2;
            if (length < 8 + 3 * static_cast<size_t>(info.components))
                return JpegProbe::Malformed;
            if (info.precision != 8)
                return JpegProbe::Precision;
            if (info.components != 1 && info.components != 3)
                return JpegProbe::Components;
            if (!info.width || !info.height)
                return JpegProbe::ZeroSize;
            return JpegProbe::Ok;
        }
        at += 2 + length;
    }
}

const char* jpegProbeNote(JpegProbe probe)
{
    switch (probe) {
    case JpegProbe::Ok:
        return "ok";
    case JpegProbe::NotJpeg:
        return "not a JPEG";
    case JpegProbe::Truncated:
        return "cut short";
    case JpegProbe::Malformed:
        return "malformed markers";
    case JpegProbe::FrameType:
        return "neither baseline nor progressive";
    case JpegProbe::Precision:
        return "not 8-bit";
    case JpegProbe::Components:
        return "neither gray nor color";
    case JpegProbe::ZeroSize:
        return "zero width or height";
    }
    return "";
}

bool jpegSize(const uint8_t* bytes, size_t size, unsigned& width, unsigned& height)
{
    JpegInfo info;
    if (probeJpeg(bytes, size, info) != JpegProbe::Ok)
        return false;
    width = info.width;
    height = info.height;
    return true;
}

bool thumbnailDimensions(unsigned mainWidth, unsigned mainHeight, unsigned& thumbnailWidth, unsigned& thumbnailHeight)
{
    static const unsigned pairs[][3] = { { 800, 450, 96 }, { 400, 240, 103 }, { 320, 240, 128 } };
    for (auto& pair : pairs) {
        if (mainWidth == pair[0] && mainHeight == pair[1]) {
            thumbnailWidth = 171;
            thumbnailHeight = pair[2];
            return true;
        }
    }
    return false;
}

bool screenshotByteSizes(size_t mainBytes, size_t thumbnailBytes)
{
    // Subtracting keeps the sum from overflowing.
    return mainBytes && mainBytes <= kScreenshotTotalCap && thumbnailBytes <= kThumbnailCap && thumbnailBytes <= kScreenshotTotalCap - mainBytes;
}

const char* attachmentStatusNote(AttachmentStatus status)
{
    switch (status) {
    case AttachmentStatus::Ok:
        return "ok";
    case AttachmentStatus::Empty:
        return "no picture";
    case AttachmentStatus::ThumbnailWithoutMain:
        return "a thumbnail with no picture";
    case AttachmentStatus::MainBytes:
        return "picture over 512 KiB";
    case AttachmentStatus::ThumbnailBytes:
        return "thumbnail over 128 KiB";
    case AttachmentStatus::TotalBytes:
        return "picture and thumbnail over 512 KiB";
    case AttachmentStatus::MainNotJpeg:
        return "picture isn't a JPEG it takes";
    case AttachmentStatus::ThumbnailNotJpeg:
        return "thumbnail isn't a JPEG it takes";
    case AttachmentStatus::MainDimensions:
        return "picture not 800x450, 400x240 or 320x240";
    case AttachmentStatus::ThumbnailDimensions:
        return "thumbnail doesn't match the picture";
    }
    return "";
}

AttachmentStatus buildScreenshotAttachments(const uint8_t* main, size_t mainSize, const uint8_t* thumbnail, size_t thumbnailSize,
    ScreenshotAttachments& out)
{
    out = { };
    bool hasMain = main && mainSize;
    bool hasThumbnail = thumbnail && thumbnailSize;
    if (!hasMain)
        return hasThumbnail ? AttachmentStatus::ThumbnailWithoutMain : AttachmentStatus::Empty;
    if (!hasThumbnail)
        thumbnailSize = 0;
    if (mainSize > kScreenshotTotalCap)
        return AttachmentStatus::MainBytes;
    if (thumbnailSize > kThumbnailCap)
        return AttachmentStatus::ThumbnailBytes;
    if (!screenshotByteSizes(mainSize, thumbnailSize))
        return AttachmentStatus::TotalBytes;
    ScreenshotAttachments checked;
    if (probeJpeg(main, mainSize, checked.mainInfo) != JpegProbe::Ok)
        return AttachmentStatus::MainNotJpeg;
    unsigned width = 0, height = 0;
    if (!thumbnailDimensions(checked.mainInfo.width, checked.mainInfo.height, width, height))
        return AttachmentStatus::MainDimensions;
    if (hasThumbnail) {
        if (probeJpeg(thumbnail, thumbnailSize, checked.thumbnailInfo) != JpegProbe::Ok)
            return AttachmentStatus::ThumbnailNotJpeg;
        if (checked.thumbnailInfo.width != width || checked.thumbnailInfo.height != height)
            return AttachmentStatus::ThumbnailDimensions;
        checked.thumbnail = thumbnail;
        checked.thumbnailSize = thumbnailSize;
    }
    checked.main = main;
    checked.mainSize = mainSize;
    out = checked;
    return AttachmentStatus::Ok;
}

SetterCall setScreenshot(void* param, const ScreenshotAttachments& attachments, SetImage setImage, SetImagePair setPair)
{
    SetterCall call;
    if (attachments.thumbnail) {
        if (!setPair)
            call.missing = true;
        else
            call.code = setPair(param, attachments.main, static_cast<uint32_t>(attachments.mainSize), attachments.thumbnail,
                static_cast<uint32_t>(attachments.thumbnailSize));
    } else if (!setImage)
        call.missing = true;
    else
        call.code = setImage(param, attachments.main, static_cast<uint32_t>(attachments.mainSize));
    return call;
}

bool chipJpegOk(const uint8_t* bytes, size_t size)
{
    ScreenshotAttachments attachments;
    if (buildScreenshotAttachments(bytes, size, nullptr, 0, attachments) != AttachmentStatus::Ok)
        return false;
    const JpegInfo& info = attachments.mainInfo;
    return !info.progressive && info.components == 3 && info.width == 800 && info.height == 450;
}

bool searchKeyOk(unsigned slot, size_t units)
{
    return slot < kSearchKeySlots && units <= kSearchKeyUnits;
}

bool feelingOk(unsigned feeling)
{
    return feeling <= kFeelingMax;
}

bool buildMemoTga(const uint8_t* rgba, size_t size, std::vector<uint8_t>& out)
{
    return buildTga(kMemoWidth, kMemoHeight, rgba, size, out);
}

bool memoTgaOk(const uint8_t* bytes, size_t size)
{
    if (!bytes || size < kMemoBytes || size > kMemoBytes + kTgaFooterSlack)
        return false;
    std::vector<uint8_t> header;
    tgaHeader(kMemoWidth, kMemoHeight, header);
    return !memcmp(bytes, header.data(), kTgaHeader);
}

bool buildStampTga(unsigned side, const uint8_t* rgba, size_t size, std::vector<uint8_t>& out)
{
    if (side != kStampSmall && side != kStampLarge)
        return false;
    return buildTga(side, side, rgba, size, out);
}

bool stampTgaOk(const uint8_t* bytes, size_t size)
{
    if (!bytes || size < kTgaHeader || bytes[16] != 32)
        return false;
    unsigned width = bytes[12] | bytes[13] << 8;
    unsigned height = bytes[14] | bytes[15] << 8;
    if (width != height || (width != kStampSmall && width != kStampLarge))
        return false;
    size_t canonical = kTgaHeader + static_cast<size_t>(width) * height * 4;
    return size >= canonical && size <= canonical + kTgaFooterSlack;
}

bool buildExtb(const std::vector<std::vector<uint8_t>>& stamps, Compress compress, std::vector<uint8_t>& out, size_t capacity)
{
    out.clear();
    if (!compress || stamps.size() > kStampMax || capacity < 8)
        return false;
    static const uint8_t magic[4] = { 'E', 'X', 'T', 'B' };
    out.assign(magic, magic + 4);
    putBe32(out, static_cast<uint32_t>(stamps.size()));
    std::vector<uint8_t> packed;
    for (auto& stamp : stamps) {
        packed.clear();
        if (!stampTgaOk(stamp.data(), stamp.size()) || !compress(stamp.data(), stamp.size(), packed) || packed.empty()
            || packed.size() + 15 > capacity - out.size()) {
            out.clear();
            return false;
        }
        putBe32(out, 0);
        putBe32(out, static_cast<uint32_t>(packed.size()));
        putBe32(out, static_cast<uint32_t>(stamp.size()));
        out.insert(out.end(), packed.begin(), packed.end());
        out.insert(out.end(), 3, 0);
    }
    return true;
}

bool readExtb(const uint8_t* bytes, size_t size, Inflate inflate, std::vector<ExtbEntry>& out)
{
    out.clear();
    if (!inflate || !bytes || size < 8 || memcmp(bytes, "EXTB", 4))
        return false;
    uint32_t count = readBe32(bytes + 4);
    if (count > kStampMax)
        return false;
    size_t at = 8;
    for (uint32_t i = 0; i < count; ++i) {
        if (size - at < 15)
            return false;
        ExtbEntry entry;
        entry.type = readBe32(bytes + at);
        size_t compressed = readBe32(bytes + at + 4);
        size_t raw = readBe32(bytes + at + 8);
        if (entry.type || compressed > size - at - 15 || !inflate(bytes + at + 12, compressed, raw, entry.bytes) || entry.bytes.size() != raw) {
            out.clear();
            return false;
        }
        out.push_back(std::move(entry));
        at += compressed + 15;
    }
    return true;
}

} // namespace Community
} // namespace Biscotti
