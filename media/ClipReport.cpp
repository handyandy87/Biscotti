// The helpers in ClipReport.h.

#include "ClipReport.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace Media::ClipReport {

namespace {

uint32_t be32(const uint8_t* at)
{
    return (uint32_t(at[0]) << 24) | (uint32_t(at[1]) << 16) | (uint32_t(at[2]) << 8) | at[3];
}

void appendNal(std::vector<uint8_t>& out, const uint8_t* unit, size_t length)
{
    static const uint8_t startCode[] = { 0, 0, 0, 1 };
    out.insert(out.end(), startCode, startCode + 4);
    out.insert(out.end(), unit, unit + length);
}

} // namespace

bool unwrapMp4(const uint8_t* data, size_t size, std::vector<uint8_t>& annexB)
{
    annexB.clear();
    size_t avcC = size;
    for (size_t at = 4; at + 4 <= size; ++at) {
        if (!memcmp(data + at, "avcC", 4)) {
            avcC = at + 4;
            break;
        }
    }
    if (avcC + 7 > size)
        return false;
    const uint8_t* record = data + avcC;
    size_t lengthSize = (record[4] & 3) + 1;
    size_t at = 6;
    unsigned spsCount = record[5] & 0x1f;
    for (unsigned index = 0; index < spsCount; ++index) {
        if (avcC + at + 2 > size)
            return false;
        size_t length = (record[at] << 8) | record[at + 1];
        if (avcC + at + 2 + length > size)
            return false;
        appendNal(annexB, record + at + 2, length);
        at += 2 + length;
    }
    if (avcC + at + 1 > size)
        return false;
    unsigned ppsCount = record[at++];
    for (unsigned index = 0; index < ppsCount; ++index) {
        if (avcC + at + 2 > size)
            return false;
        size_t length = (record[at] << 8) | record[at + 1];
        if (avcC + at + 2 + length > size)
            return false;
        appendNal(annexB, record + at + 2, length);
        at += 2 + length;
    }

    // The top-level boxes, for mdat.
    size_t box = 0;
    while (box + 8 <= size) {
        uint64_t boxSize = be32(data + box);
        size_t header = 8;
        if (boxSize == 1 && box + 16 <= size) {
            boxSize = (uint64_t(be32(data + box + 8)) << 32) | be32(data + box + 12);
            header = 16;
        } else if (!boxSize)
            boxSize = size - box;
        if (boxSize < header || box + boxSize > size)
            boxSize = size - box;
        if (!memcmp(data + box + 4, "mdat", 4)) {
            size_t position = box + header;
            size_t end = box + boxSize;
            while (position + lengthSize <= end) {
                size_t length = 0;
                for (size_t byte = 0; byte < lengthSize; ++byte)
                    length = (length << 8) | data[position + byte];
                position += lengthSize;
                if (!length || position + length > end)
                    break;
                appendNal(annexB, data + position, length);
                position += length;
            }
            return true;
        }
        box += boxSize;
    }
    return false;
}

bool load(const uint8_t* data, size_t size, Clip& clip, std::string& error)
{
    clip = Clip();
    std::vector<uint8_t> unwrapped;
    if (size > 12 && !memcmp(data + 4, "ftyp", 4)) {
        if (!unwrapMp4(data, size, unwrapped)) {
            error = "can't read the MP4's avcC and mdat";
            return false;
        }
        data = unwrapped.data();
        size = unwrapped.size();
    }
    clip.hasSequence = H264::sequenceInfoIn(data, size, clip.sequence);
    if (!clip.hasSequence) {
        error = "no SPS";
        return false;
    }

    Picture current;
    bool haveSlice = false;
    auto close = [&] {
        if (haveSlice)
            clip.pictures.push_back(std::move(current));
        current = Picture();
        haveSlice = false;
    };
    H264::eachNal(data, size, [&](uint8_t type, const uint8_t* unit, size_t length) {
        bool slice = type == 1 || type == 5;
        if (slice) {
            auto structure = H264::sliceStructure(unit, length, clip.sequence);
            // A slice with first_mb_in_slice 0 starts a picture, and a second field's first slice does too.
            if (haveSlice && structure.found && !structure.firstMb)
                close();
            if (!haveSlice) {
                current.structure = structure;
                current.keyframe = type == 5;
                haveSlice = true;
            }
        } else if (haveSlice && (type == 6 || type == 7 || type == 8 || type == 9))
            close();
        appendNal(current.data, unit, length);
    });
    close();
    if (clip.pictures.empty()) {
        error = "no slices";
        return false;
    }
    return true;
}

Counts count(const Clip& clip)
{
    Counts counts;
    bool waiting = false;
    bool waitingBottom = false;
    for (auto& picture : clip.pictures) {
        ++counts.pictures;
        if (!picture.structure.field) {
            ++counts.frameCoded;
            ++counts.frames;
            if (waiting)
                ++counts.unpaired;
            waiting = false;
            continue;
        }
        picture.structure.bottom ? ++counts.bottomFields : ++counts.topFields;
        if (waiting && waitingBottom != picture.structure.bottom) {
            waiting = false;
            continue;
        }
        if (waiting)
            ++counts.unpaired;
        ++counts.frames;
        waiting = true;
        waitingBottom = picture.structure.bottom;
    }
    if (waiting)
        ++counts.unpaired;
    return counts;
}

std::string describe(const H264::SequenceInfo& sequence)
{
    char buffer[256];
    snprintf(buffer, sizeof(buffer), "profile %u level %u %ux%u frame_mbs_only_flag %d mb_adaptive_frame_field_flag %d refs %u order type %u",
        sequence.profile, sequence.level, sequence.width, sequence.height, sequence.framesOnly ? 1 : 0, sequence.mbaff ? 1 : 0,
        sequence.refs, sequence.orderType);
    return buffer;
}

std::string describe(const Counts& counts)
{
    char buffer[160];
    snprintf(buffer, sizeof(buffer), "%u frame-coded, %u top fields, %u bottom fields, %u frames, %u unpaired", counts.frameCoded,
        counts.topFields, counts.bottomFields, counts.frames, counts.unpaired);
    return buffer;
}

const char* structureName(const H264::SequenceInfo& sequence, const Counts& counts)
{
    if (sequence.framesOnly)
        return "progressive";
    if (!counts.topFields && !counts.bottomFields)
        return sequence.mbaff ? "MBAFF" : "interlaced SPS, frame pictures";
    return counts.frameCoded ? "PAFF+frames" : "PAFF";
}

void Timing::add(double ms)
{
    shortest = count ? std::min(shortest, ms) : ms;
    ++count;
    total += ms;
    longest = std::max(longest, ms);
}

void Decode::add(const Picture& picture, double ms)
{
    m_pictures.add(ms);
    if (!picture.structure.field) {
        if (m_waiting)
            m_frames.add(m_waitingMs);
        m_waiting = false;
        m_frames.add(ms);
        return;
    }
    if (m_waiting && m_waitingBottom != picture.structure.bottom) {
        m_frames.add(m_waitingMs + ms);
        m_waiting = false;
        return;
    }
    if (m_waiting)
        m_frames.add(m_waitingMs);
    m_waiting = true;
    m_waitingBottom = picture.structure.bottom;
    m_waitingMs = ms;
}

void Decode::finish()
{
    if (m_waiting)
        m_frames.add(m_waitingMs);
    m_waiting = false;
}

std::string Decode::describe() const
{
    char buffer[256];
    snprintf(buffer, sizeof(buffer), "per picture %.2f ms average (%.2f to %.2f) over %u, per frame %.2f ms average (%.2f to %.2f) over %u",
        m_pictures.average(), m_pictures.shortest, m_pictures.longest, m_pictures.count, m_frames.average(), m_frames.shortest,
        m_frames.longest, m_frames.count);
    return buffer;
}

double combRatio(const uint8_t* luma, int pitch, int width, int height)
{
    if (!luma || width <= 0 || height < 3)
        return 0;
    double adjacent = 0;
    double apart = 0;
    for (int row = 0; row + 2 < height; ++row) {
        const uint8_t* a = luma + static_cast<size_t>(row) * pitch;
        const uint8_t* b = a + pitch;
        const uint8_t* c = b + pitch;
        for (int column = 0; column < width; ++column) {
            adjacent += std::abs(int(a[column]) - int(b[column]));
            apart += std::abs(int(a[column]) - int(c[column]));
        }
    }
    return apart > 0 ? adjacent / apart : (adjacent > 0 ? 1000 : 0);
}

} // namespace Media::ClipReport
