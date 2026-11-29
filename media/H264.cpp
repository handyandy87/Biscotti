// The helpers in H264.h.

#include "H264.h"

#include <algorithm>
#include <iterator>
#include <vector>

namespace Media::H264 {

namespace {

// An RBSP's bits, emulation prevention bytes taken out, read past the end as zeros.
class Bits {
public:
    Bits(const uint8_t* data, size_t size)
    {
        int zeros = 0;
        for (size_t index = 0; index < size; ++index) {
            if (zeros >= 2 && data[index] == 3) {
                zeros = 0;
                continue;
            }
            zeros = data[index] ? 0 : zeros + 1;
            m_bytes.push_back(data[index]);
        }
    }

    uint32_t bit()
    {
        if (m_at >= m_bytes.size() * 8) {
            m_over = true;
            return 0;
        }
        uint32_t value = (m_bytes[m_at / 8] >> (7 - m_at % 8)) & 1;
        ++m_at;
        return value;
    }

    // Up to 32 bits. Any other count marks the read as over.
    uint32_t bits(int count)
    {
        if (count < 0 || count > 32) {
            m_over = true;
            return 0;
        }
        uint32_t value = 0;
        while (count--)
            value = (value << 1) | bit();
        return value;
    }

    // An Exp-Golomb code has at most 31 leading zeros; more marks the read as over.
    uint32_t ue()
    {
        int zeros = 0;
        while (!bit()) {
            if (m_over || ++zeros > 31) {
                m_over = true;
                return 0;
            }
        }
        return zeros ? ((1u << zeros) - 1 + bits(zeros)) : 0;
    }

    int32_t se()
    {
        uint32_t value = ue();
        return value & 1 ? static_cast<int32_t>((value + 1) / 2) : -static_cast<int32_t>(value / 2);
    }

    bool ok() const { return !m_over; }

private:
    std::vector<uint8_t> m_bytes;
    size_t m_at { 0 };
    bool m_over { false };
};

// What's after the three bytes up to the VUI's reorder count: the picture size, the reference
// frames and the picture order count type, which pictureSize() and sequenceInfo() both take.
struct Parsed {
    uint32_t width { 0 };
    uint32_t height { 0 };
    uint32_t refs { 0 };
    uint32_t orderType { 0 };
    int reorder { -1 };
    bool framesOnly { true };
    bool mbaff { false };
    uint32_t log2MaxFrameNum { 4 };
    bool separatePlanes { false };
    int fullRange { -1 };
    int matrix { -1 };
};

void skipHrd(Bits& bits)
{
    uint32_t count = bits.ue() + 1;
    bits.bits(8);
    for (uint32_t index = 0; index < count && index < 32 && bits.ok(); ++index) {
        bits.ue();
        bits.ue();
        bits.bit();
    }
    bits.bits(20);
}

bool parse(const uint8_t* sps, size_t length, Parsed& parsed)
{
    if (length < 2)
        return false;
    Bits bits(sps + 1, length - 1);
    uint32_t profile = bits.bits(8);
    bits.bits(16);
    bits.ue();
    uint32_t chroma = 1;
    bool separatePlanes = false;
    static const uint32_t highProfiles[] = { 100, 110, 122, 244, 44, 83, 86, 118, 128, 138, 139, 134, 135 };
    if (std::find(std::begin(highProfiles), std::end(highProfiles), profile) != std::end(highProfiles)) {
        chroma = bits.ue();
        if (chroma > 3)
            return false;
        if (chroma == 3)
            separatePlanes = bits.bit();
        bits.ue();
        bits.ue();
        bits.bit();
        if (bits.bit()) {
            for (int list = 0; list < (chroma == 3 ? 12 : 8); ++list) {
                if (!bits.bit())
                    continue;
                int count = list < 6 ? 16 : 64;
                int last = 8;
                int next = 8;
                for (int index = 0; index < count; ++index) {
                    if (next)
                        next = (last + bits.se() + 256) % 256;
                    last = next ? next : last;
                }
            }
        }
    }
    // The ranges the spec allows: frame_num up to 16 bits, order count types 0 to 2, at most 255
    // offsets in a cycle.
    uint32_t log2MaxFrameNum = bits.ue() + 4;
    uint32_t orderType = bits.ue();
    if (log2MaxFrameNum > 16 || orderType > 2)
        return false;
    if (orderType == 0)
        bits.ue();
    else if (orderType == 1) {
        bits.bit();
        bits.se();
        bits.se();
        uint32_t cycle = bits.ue();
        if (cycle > 255)
            return false;
        for (uint32_t index = 0; index < cycle && bits.ok(); ++index)
            bits.se();
    }
    uint32_t refs = bits.ue();
    bits.bit();
    uint32_t widthInBlocks = bits.ue() + 1;
    uint32_t heightInUnits = bits.ue() + 1;
    uint32_t framesOnly = bits.bit();
    uint32_t mbaff = 0;
    if (!framesOnly)
        mbaff = bits.bit();
    bits.bit();
    uint32_t cropLeft = 0, cropRight = 0, cropTop = 0, cropBottom = 0;
    if (bits.bit()) {
        cropLeft = bits.ue();
        cropRight = bits.ue();
        cropTop = bits.ue();
        cropBottom = bits.ue();
    }
    if (!bits.ok())
        return false;
    // Sizes past 4096 macroblocks a side, and crops that take the whole picture, are refused.
    if (widthInBlocks > 4096 || heightInUnits > 4096)
        return false;
    uint64_t unitX = chroma == 1 || chroma == 2 ? 2 : 1;
    uint64_t unitY = (chroma == 1 ? 2 : 1) * (2 - framesOnly);
    uint64_t fullWidth = uint64_t(widthInBlocks) * 16;
    uint64_t fullHeight = uint64_t(2 - framesOnly) * heightInUnits * 16;
    uint64_t cropX = (uint64_t(cropLeft) + cropRight) * unitX;
    uint64_t cropY = (uint64_t(cropTop) + cropBottom) * unitY;
    if (cropX >= fullWidth || cropY >= fullHeight)
        return false;
    parsed.width = static_cast<uint32_t>(fullWidth - cropX);
    parsed.height = static_cast<uint32_t>(fullHeight - cropY);
    parsed.refs = refs;
    parsed.orderType = orderType;
    parsed.reorder = -1;
    parsed.framesOnly = framesOnly;
    parsed.mbaff = mbaff;
    parsed.log2MaxFrameNum = log2MaxFrameNum;
    parsed.separatePlanes = separatePlanes;

    // The VUI, as far as max_num_reorder_frames. A VUI cut short leaves the reorder count unknown.
    if (!bits.bit())
        return true;
    if (bits.bit() && bits.bits(8) == 255)
        bits.bits(32);
    if (bits.bit())
        bits.bit();
    // video_signal_type: video_format, video_full_range_flag, then the colour description's
    // primaries, transfer and matrix_coefficients.
    if (bits.bit()) {
        int fullRange = static_cast<int>(bits.bits(4) & 1);
        int matrix = -1;
        if (bits.bit())
            matrix = static_cast<int>(bits.bits(24) & 0xff);
        if (bits.ok()) {
            parsed.fullRange = fullRange;
            parsed.matrix = matrix;
        }
    }
    if (bits.bit()) {
        bits.ue();
        bits.ue();
    }
    if (bits.bit()) {
        bits.bits(32);
        bits.bits(32);
        bits.bit();
    }
    bool nalHrd = bits.bit();
    if (nalHrd)
        skipHrd(bits);
    bool vclHrd = bits.bit();
    if (vclHrd)
        skipHrd(bits);
    if (nalHrd || vclHrd)
        bits.bit();
    bits.bit();
    if (!bits.bit())
        return true;
    bits.bit();
    for (int skip = 0; skip < 4; ++skip)
        bits.ue();
    uint32_t reorder = bits.ue();
    bits.ue();
    if (bits.ok())
        parsed.reorder = static_cast<int>(reorder);
    return true;
}

} // namespace

bool pictureSize(const uint8_t* sps, size_t length, uint32_t& width, uint32_t& height)
{
    Parsed parsed;
    if (!parse(sps, length, parsed))
        return false;
    width = parsed.width;
    height = parsed.height;
    return true;
}

void eachNal(const uint8_t* data, size_t size, const std::function<void(uint8_t type, const uint8_t* unit, size_t length)>& visit)
{
    auto startFrom = [&](size_t from) {
        for (size_t index = from; index + 3 <= size; ++index) {
            if (!data[index] && !data[index + 1] && data[index + 2] == 1)
                return index;
        }
        return size;
    };
    size_t start = startFrom(0);
    while (start < size) {
        size_t payload = start + 3;
        size_t next = startFrom(payload);
        size_t end = next;
        // A four-byte start code's leading zero belongs to the next unit.
        while (end > payload && !data[end - 1])
            --end;
        if (payload < end)
            visit(data[payload] & 0x1f, data + payload, end - payload);
        start = next;
    }
}

bool pictureSizeIn(const uint8_t* data, size_t size, uint32_t& width, uint32_t& height)
{
    bool found = false;
    eachNal(data, size, [&](uint8_t type, const uint8_t* unit, size_t length) {
        if (type == 7)
            found |= pictureSize(unit, length, width, height);
    });
    return found;
}

bool sequenceInfo(const uint8_t* sps, size_t length, SequenceInfo& info)
{
    if (length < 4)
        return false;
    info.profile = sps[1];
    info.constraints = sps[2];
    info.level = sps[3];
    Parsed parsed;
    info.parsed = parse(sps, length, parsed);
    info.width = parsed.width;
    info.height = parsed.height;
    info.refs = parsed.refs;
    info.orderType = parsed.orderType;
    info.reorder = parsed.reorder;
    info.framesOnly = parsed.framesOnly;
    info.mbaff = parsed.mbaff;
    info.log2MaxFrameNum = parsed.log2MaxFrameNum;
    info.separatePlanes = parsed.separatePlanes;
    info.fullRange = parsed.fullRange;
    info.matrix = parsed.matrix;
    return true;
}

bool sequenceInfoIn(const uint8_t* data, size_t size, SequenceInfo& info)
{
    bool found = false;
    eachNal(data, size, [&](uint8_t type, const uint8_t* unit, size_t length) {
        if (type == 7 && !found)
            found = sequenceInfo(unit, length, info);
    });
    return found;
}

bool colorIn(const uint8_t* data, size_t size, int& matrix, int& fullRange)
{
    const uint8_t* last = nullptr;
    size_t lastLength = 0;
    eachNal(data, size, [&](uint8_t type, const uint8_t* unit, size_t length) {
        if (type == 7) {
            last = unit;
            lastLength = length;
        }
    });
    Parsed parsed;
    if (!last || !parse(last, lastLength, parsed))
        return false;
    matrix = parsed.matrix;
    fullRange = parsed.fullRange;
    return true;
}

std::vector<uint8_t> spsIn(const uint8_t* data, size_t size)
{
    std::vector<uint8_t> sps;
    eachNal(data, size, [&](uint8_t type, const uint8_t* unit, size_t length) {
        if (type == 7)
            sps.assign(unit, unit + length);
    });
    return sps;
}

PictureKind pictureKind(const uint8_t* data, size_t size)
{
    PictureKind kind;
    for (size_t index = 0; index + 3 < size; ++index) {
        if (data[index] || data[index + 1] || data[index + 2] != 1)
            continue;
        const uint8_t* header = data + index + 3;
        uint8_t type = *header & 0x1f;
        if (type != 1 && type != 5) {
            index += 2;
            continue;
        }
        // first_mb_in_slice and slice_type fit in a few bytes.
        Bits bits(header + 1, std::min<size_t>(16, static_cast<size_t>(data + size - header - 1)));
        bits.ue();
        uint32_t sliceType = bits.ue();
        if (!bits.ok())
            return kind;
        static const char kTypes[] = { 'P', 'B', 'I', 'S', 'S' };
        kind.found = true;
        kind.reference = (*header & 0x60) != 0;
        kind.idr = type == 5;
        kind.type = kTypes[sliceType % 5];
        return kind;
    }
    return kind;
}

SliceStructure sliceStructure(const uint8_t* unit, size_t length, const SequenceInfo& sequence)
{
    SliceStructure structure;
    if (length < 2 || !sequence.parsed)
        return structure;
    uint8_t type = unit[0] & 0x1f;
    if (type != 1 && type != 5)
        return structure;
    // first_mb_in_slice, slice_type, pps id, colour plane, frame_num, then the field flags.
    Bits bits(unit + 1, std::min<size_t>(24, length - 1));
    structure.firstMb = bits.ue();
    bits.ue();
    bits.ue();
    if (sequence.separatePlanes)
        bits.bits(2);
    bits.bits(static_cast<int>(sequence.log2MaxFrameNum));
    if (!sequence.framesOnly) {
        structure.field = bits.bit();
        if (structure.field)
            structure.bottom = bits.bit();
    }
    structure.found = bits.ok();
    return structure;
}

} // namespace Media::H264
