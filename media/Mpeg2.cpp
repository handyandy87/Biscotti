// The MPEG-2 video helpers in Mpeg2.h.

#include "Mpeg2.h"

#include <algorithm>

namespace Media::Mpeg2 {

namespace {

constexpr uint8_t kPicture = 0x00;
constexpr uint8_t kSequence = 0xb3;
constexpr uint8_t kExtension = 0xb5;
constexpr uint8_t kGop = 0xb8;

// The offset of the byte after the next 00 00 01 at or past from, with code set to the one after
// it, or size when there's none.
size_t nextStart(const uint8_t* data, size_t size, size_t from, uint8_t& code)
{
    for (size_t at = from; at + 4 <= size; ++at) {
        if (!data[at] && !data[at + 1] && data[at + 2] == 1) {
            code = data[at + 3];
            return at + 4;
        }
    }
    return size;
}

} // namespace

bool pictureSizeIn(const uint8_t* data, size_t size, uint32_t& width, uint32_t& height)
{
    uint8_t code = 0;
    size_t at = 0;
    while ((at = nextStart(data, size, at, code)) < size) {
        if (code != kSequence)
            continue;
        if (at + 4 > size)
            return false;
        uint32_t w = static_cast<uint32_t>(data[at]) << 4 | data[at + 1] >> 4;
        uint32_t h = static_cast<uint32_t>(data[at + 1] & 0x0f) << 8 | data[at + 2];
        // The header is 8 bytes, and the extension after it, when there is one, holds the high bits.
        uint8_t next = 0;
        size_t extension = nextStart(data, size, at, next);
        if (extension + 3 <= size && next == kExtension && data[extension] >> 4 == 1) {
            w |= static_cast<uint32_t>((data[extension + 1] & 1) << 1 | data[extension + 2] >> 7) << 12;
            h |= static_cast<uint32_t>(data[extension + 2] >> 5 & 3) << 12;
        }
        if (!w || !h)
            return false;
        width = w;
        height = h;
        return true;
    }
    return false;
}

int chromaFormatIn(const uint8_t* data, size_t size)
{
    uint8_t code = 0;
    size_t at = 0;
    while ((at = nextStart(data, size, at, code)) < size) {
        if (code != kSequence)
            continue;
        uint8_t next = 0;
        size_t extension = nextStart(data, size, at, next);
        if (extension >= size)
            return 0;
        if (next != kExtension || data[extension] >> 4 != 1)
            return 1;
        if (extension + 2 > size)
            return 0;
        // 0 is reserved, and reads as not known.
        return data[extension + 1] >> 1 & 3;
    }
    return 0;
}

PictureKind pictureKind(const uint8_t* data, size_t size)
{
    PictureKind kind;
    uint8_t code = 0;
    size_t at = 0;
    while ((at = nextStart(data, size, at, code)) < size) {
        if (code != kPicture)
            continue;
        if (at + 2 > size)
            return kind;
        unsigned type = data[at + 1] >> 3 & 7;
        if (type < 1 || type > 4)
            return kind;
        kind.found = true;
        kind.type = "IPBD"[type - 1];
        kind.reference = type != 3;
        return kind;
    }
    return kind;
}

PictureStart pictureStartIn(const uint8_t* data, size_t size)
{
    PictureStart start;
    start.at = size;
    uint8_t code = 0;
    size_t at = 0;
    size_t begin = size;
    bool gop = false;
    while ((at = nextStart(data, size, at, code)) < size) {
        if (code != kSequence && code != kGop && code != kPicture)
            continue;
        begin = std::min(begin, at - 4);
        gop = gop || code == kGop;
        if (code != kPicture)
            continue;
        if (at + 2 > size)
            return start;
        start.at = begin;
        start.gop = gop;
        start.temporalReference = data[at] << 2 | data[at + 1] >> 6;
        return start;
    }
    return start;
}

uint32_t framePeriodIn(const uint8_t* data, size_t size, uint32_t timescale)
{
    // Frames a second for frame_rate_code 1 to 8, as numerator and denominator.
    static const uint32_t rates[8][2] = { { 24000, 1001 }, { 24, 1 }, { 25, 1 }, { 30000, 1001 }, { 30, 1 }, { 50, 1 },
        { 60000, 1001 }, { 60, 1 } };
    uint8_t code = 0;
    size_t at = 0;
    while ((at = nextStart(data, size, at, code)) < size) {
        if (code != kSequence)
            continue;
        if (at + 4 > size)
            return 0;
        unsigned rate = data[at + 3] & 0x0f;
        if (rate < 1 || rate > 8)
            return 0;
        return static_cast<uint32_t>(uint64_t(timescale) * rates[rate - 1][1] / rates[rate - 1][0]);
    }
    return 0;
}

std::vector<uint8_t> sequenceHeaderIn(const uint8_t* data, size_t size)
{
    uint8_t code = 0;
    size_t at = 0;
    while ((at = nextStart(data, size, at, code)) < size) {
        if (code != kSequence)
            continue;
        size_t begin = at - 4;
        // The header runs to the first start code that isn't an extension.
        size_t end = at;
        while ((end = nextStart(data, size, end, code)) < size) {
            if (code != kExtension)
                return std::vector<uint8_t>(data + begin, data + end - 4);
        }
        return std::vector<uint8_t>(data + begin, data + size);
    }
    return { };
}

} // namespace Media::Mpeg2
