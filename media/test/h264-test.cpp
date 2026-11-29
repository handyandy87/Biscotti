// Builds SPS and slice NAL units from the H.264 syntax and checks what Media::H264 reads out of them:
//
//   h264-test
//
// Main profile level 3.2 at 1280x720, High level 4.2 at 1920x1080 with the bottom 8 rows cropped
// off, Baseline level 3.1 at 640x360, and Main 4.0 at 1920x1080 with a VUI that has timing, an HRD
// and a reorder count, the way a stitched ad's SPS comes. Each has to give its profile, constraint
// flags, level, picture size, reference frames, order count type and reorder count, in a bare NAL
// unit and in Annex B bytes behind an access unit delimiter, where the first SPS is the one that
// counts and the last one's bytes are the ones spsIn() gives. A unit that stops short has to be
// refused. Access units with I, P and B slices, reference and not, have to give their picture
// kind from the first slice. Exits 1 on any failure.

#include "H264.h"

#include <cstdio>
#include <vector>

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        ++failures;
}

class BitWriter {
public:
    void bit(unsigned value)
    {
        if (m_used % 8 == 0)
            m_bytes.push_back(0);
        if (value)
            m_bytes.back() |= 0x80 >> (m_used % 8);
        ++m_used;
    }

    void bits(unsigned value, int count)
    {
        while (count--)
            bit((value >> count) & 1);
    }

    void ue(unsigned value)
    {
        unsigned coded = value + 1;
        int length = 0;
        while ((coded >> length) > 1)
            ++length;
        bits(0, length);
        bits(coded, length + 1);
    }

    // The RBSP's stop bit, then zeros up to the byte.
    std::vector<uint8_t> finish()
    {
        bit(1);
        return m_bytes;
    }

private:
    std::vector<uint8_t> m_bytes;
    size_t m_used { 0 };
};

struct Spec {
    unsigned profile;
    unsigned constraints;
    unsigned level;
    unsigned widthInMbs;
    unsigned heightInMbs;
    // Cropped rows at the bottom, in 4:2:0 frame units of 2.
    unsigned cropBottom;
    unsigned refs { 4 };
    unsigned orderType { 0 };
    // A VUI with max_num_reorder_frames this, or none when below 0.
    int reorder { -1 };
    // The VUI's matrix_coefficients and video_full_range_flag.
    unsigned matrix { 1 };
    unsigned fullRange { 0 };
    unsigned log2MaxFrameNumMinus4 { 0 };
};

// The bytes of an SPS NAL unit, header byte included, with emulation prevention put in.
std::vector<uint8_t> buildSps(const Spec& spec)
{
    BitWriter writer;
    writer.bits(spec.profile, 8);
    writer.bits(spec.constraints, 8);
    writer.bits(spec.level, 8);
    writer.ue(0);
    if (spec.profile == 100) {
        // 4:2:0, 8 bits, no lossless bypass, no scaling matrices.
        writer.ue(1);
        writer.ue(0);
        writer.ue(0);
        writer.bit(0);
        writer.bit(0);
    }
    // log2_max_frame_num, pic_order_cnt_type with type 0's log2_max_lsb, the reference frames, no gaps.
    writer.ue(spec.log2MaxFrameNumMinus4);
    writer.ue(spec.orderType);
    if (spec.orderType == 0)
        writer.ue(0);
    writer.ue(spec.refs);
    writer.bit(0);
    writer.ue(spec.widthInMbs - 1);
    writer.ue(spec.heightInMbs - 1);
    // frame_mbs_only, direct_8x8_inference.
    writer.bit(1);
    writer.bit(1);
    if (spec.cropBottom) {
        writer.bit(1);
        writer.ue(0);
        writer.ue(0);
        writer.ue(0);
        writer.ue(spec.cropBottom);
    } else
        writer.bit(0);
    if (spec.reorder < 0)
        writer.bit(0);
    else {
        writer.bit(1);
        // Square pixels, no overscan, video signal type with colors, no chroma location.
        writer.bit(1);
        writer.bits(1, 8);
        writer.bit(0);
        writer.bit(1);
        writer.bits(5, 3);
        writer.bit(spec.fullRange);
        writer.bit(1);
        writer.bits(0x010100 | spec.matrix, 24);
        writer.bit(0);
        // Timing that says nothing true, then a NAL HRD with one CPB and no VCL HRD.
        writer.bit(1);
        writer.bits(1, 32);
        writer.bits(120, 32);
        writer.bit(0);
        writer.bit(1);
        writer.ue(0);
        writer.bits(0x44, 8);
        writer.ue(12345);
        writer.ue(67890);
        writer.bit(0);
        writer.bits(0xfffff, 20);
        writer.bit(0);
        writer.bit(0);
        writer.bit(0);
        // The bitstream restriction.
        writer.bit(1);
        writer.bit(1);
        writer.ue(2);
        writer.ue(1);
        writer.ue(16);
        writer.ue(16);
        writer.ue(static_cast<unsigned>(spec.reorder));
        writer.ue(spec.refs);
    }
    std::vector<uint8_t> rbsp = writer.finish();

    std::vector<uint8_t> unit { 0x67 };
    int zeros = 0;
    for (uint8_t byte : rbsp) {
        if (zeros >= 2 && byte <= 3) {
            unit.push_back(3);
            zeros = 0;
        }
        unit.push_back(byte);
        zeros = byte ? 0 : zeros + 1;
    }
    return unit;
}

void appendNal(std::vector<uint8_t>& out, const std::vector<uint8_t>& unit)
{
    const uint8_t startCode[] = { 0, 0, 0, 1 };
    out.insert(out.end(), startCode, startCode + 4);
    out.insert(out.end(), unit.begin(), unit.end());
}

// The VUI's color description through sequenceInfo() and colorIn(), which takes the last SPS.
void color()
{
    printf("an SPS's matrix and range\n");
    Spec sd { 77, 0, 30, 45, 36, 0 };
    sd.reorder = 0;
    sd.matrix = 6;
    sd.fullRange = 1;
    auto sps = buildSps(sd);
    Media::H264::SequenceInfo info;
    check(Media::H264::sequenceInfo(sps.data(), sps.size(), info) && info.matrix == 6 && info.fullRange == 1, "SMPTE 170M, full range");
    Spec hd { 100, 0, 40, 80, 45, 0 };
    hd.reorder = 2;
    std::vector<uint8_t> stream;
    appendNal(stream, sps);
    appendNal(stream, buildSps(hd));
    int matrix = -1;
    int fullRange = -1;
    check(Media::H264::colorIn(stream.data(), stream.size(), matrix, fullRange) && matrix == 1 && fullRange == 0, "the last SPS's: BT.709, limited");
    Spec bare { 66, 0, 30, 20, 15, 0 };
    sps = buildSps(bare);
    stream.clear();
    appendNal(stream, sps);
    check(Media::H264::colorIn(stream.data(), stream.size(), matrix, fullRange) && matrix == -1 && fullRange == -1, "no VUI says nothing");
    check(!Media::H264::colorIn(sps.data() + 1, 0, matrix, fullRange), "no SPS, no answer");
}

void checkSpec(const char* name, const Spec& spec, uint32_t width, uint32_t height)
{
    printf("%s\n", name);
    std::vector<uint8_t> sps = buildSps(spec);

    Media::H264::SequenceInfo info;
    check(Media::H264::sequenceInfo(sps.data(), sps.size(), info), "reads a bare SPS");
    check(info.profile == spec.profile, "profile");
    check(info.constraints == spec.constraints, "constraint flags");
    check(info.level == spec.level, "level");

    uint32_t w = 0, h = 0;
    check(Media::H264::pictureSize(sps.data(), sps.size(), w, h) && w == width && h == height, "picture size");
    check(info.parsed && info.width == width && info.height == height, "picture size in the info");
    check(info.refs == spec.refs && info.orderType == spec.orderType, "reference frames and order count type");
    check(info.reorder == spec.reorder, "reorder count");

    // An access unit delimiter, this SPS, a PPS, then a second SPS for another stream that must
    // not be the one found.
    std::vector<uint8_t> stream;
    appendNal(stream, { 0x09, 0xf0 });
    appendNal(stream, sps);
    appendNal(stream, { 0x68, 0xce, 0x3c, 0x80 });
    appendNal(stream, buildSps({ 66, 0xc0, 10, 20, 15, 0 }));
    Media::H264::SequenceInfo first;
    check(Media::H264::sequenceInfoIn(stream.data(), stream.size(), first), "finds an SPS in Annex B bytes");
    check(first.profile == spec.profile && first.constraints == spec.constraints && first.level == spec.level, "takes the first SPS");
    std::vector<uint8_t> other = buildSps({ 66, 0xc0, 10, 20, 15, 0 });
    check(Media::H264::spsIn(stream.data(), stream.size()) == other, "spsIn() gives the last SPS's bytes");
}

// A coded slice NAL unit with its header byte, cut after the fields pictureKind() reads.
std::vector<uint8_t> buildSlice(unsigned refIdc, unsigned nalType, unsigned firstMb, unsigned sliceType)
{
    BitWriter writer;
    writer.ue(firstMb);
    writer.ue(sliceType);
    writer.ue(0);
    std::vector<uint8_t> unit { static_cast<uint8_t>(refIdc << 5 | nalType) };
    for (uint8_t byte : writer.finish())
        unit.push_back(byte);
    return unit;
}

void checkPictureKind(const char* what, const std::vector<uint8_t>& unit, bool found, bool reference, bool idr, char type)
{
    Media::H264::PictureKind kind = Media::H264::pictureKind(unit.data(), unit.size());
    check(kind.found == found && kind.reference == reference && kind.idr == idr && kind.type == type, what);
}

void checkPictureKinds()
{
    printf("Picture kinds\n");
    // A delimiter, an SEI and the parameter sets go ahead of a keyframe's slice.
    std::vector<uint8_t> keyframe;
    appendNal(keyframe, { 0x09, 0xf0 });
    appendNal(keyframe, { 0x06, 0x05, 0x02, 0x00, 0x00, 0x80 });
    appendNal(keyframe, buildSps({ 100, 0x00, 42, 120, 68, 4 }));
    appendNal(keyframe, { 0x68, 0xce, 0x3c, 0x80 });
    appendNal(keyframe, buildSlice(3, 5, 0, 7));
    checkPictureKind("an IDR keyframe behind its SEI and parameter sets", keyframe, true, true, true, 'I');

    std::vector<uint8_t> p;
    appendNal(p, { 0x09, 0x30 });
    appendNal(p, buildSlice(2, 1, 0, 5));
    checkPictureKind("a reference P picture", p, true, true, false, 'P');

    std::vector<uint8_t> b;
    appendNal(b, { 0x09, 0x50 });
    appendNal(b, buildSlice(0, 1, 0, 6));
    appendNal(b, buildSlice(0, 1, 4080, 1));
    checkPictureKind("a B picture nothing refers to, by its first slice", b, true, false, false, 'B');

    std::vector<uint8_t> referenceB { 0, 0, 1 };
    std::vector<uint8_t> slice = buildSlice(1, 1, 8159, 1);
    referenceB.insert(referenceB.end(), slice.begin(), slice.end());
    checkPictureKind("a reference B picture after a three-byte start code, its first slice far down", referenceB, true, true, false, 'B');

    std::vector<uint8_t> seiOnly;
    appendNal(seiOnly, { 0x06, 0x05, 0x02, 0x00, 0x00, 0x80 });
    checkPictureKind("no slice: not found and counted as a reference", seiOnly, false, true, false, 0);
    checkPictureKind("no bytes", { }, false, true, false, 0);
    std::vector<uint8_t> cut { 0, 0, 0, 1, 0x01 };
    checkPictureKind("a slice cut after its header byte", cut, false, true, false, 0);
}

// Fields out of the spec's ranges and Exp-Golomb codes too long to be one are refused, and
// nothing reads more than 32 bits at once.
void malformed()
{
    printf("Malformed input\n");
    Media::H264::SequenceInfo info;
    Spec longFrameNum { 77, 0, 30, 45, 36, 0 };
    longFrameNum.log2MaxFrameNumMinus4 = 13;
    auto sps = buildSps(longFrameNum);
    check(Media::H264::sequenceInfo(sps.data(), sps.size(), info) && !info.parsed, "a frame_num past 16 bits");
    longFrameNum.log2MaxFrameNumMinus4 = 12;
    sps = buildSps(longFrameNum);
    check(Media::H264::sequenceInfo(sps.data(), sps.size(), info) && info.parsed && info.log2MaxFrameNum == 16, "a 16-bit frame_num");
    Spec badOrder { 77, 0, 30, 45, 36, 0 };
    badOrder.orderType = 3;
    sps = buildSps(badOrder);
    check(Media::H264::sequenceInfo(sps.data(), sps.size(), info) && !info.parsed, "order count type 3");
    Spec wide { 77, 0, 30, 5000, 36, 0 };
    sps = buildSps(wide);
    uint32_t w = 0, h = 0;
    check(!Media::H264::pictureSize(sps.data(), sps.size(), w, h), "5000 macroblocks wide");
    Spec cropped { 77, 0, 30, 45, 36, 300 };
    sps = buildSps(cropped);
    check(!Media::H264::pictureSize(sps.data(), sps.size(), w, h), "a crop taller than the picture");

    // 32 zero bits where slice_type's code starts.
    const uint8_t zeros[] = { 0, 0, 1, 0x41, 0x80, 0, 0, 0, 0, 0x80 };
    check(!Media::H264::pictureKind(zeros, sizeof(zeros)).found, "a slice_type code with 32 leading zeros");
    const uint8_t allZeros[] = { 0, 0, 1, 0x41, 0, 0, 0, 0 };
    check(!Media::H264::pictureKind(allZeros, sizeof(allZeros)).found, "a slice of zeros");

    Media::H264::SequenceInfo forged;
    forged.parsed = true;
    forged.log2MaxFrameNum = 40;
    std::vector<uint8_t> slice = buildSlice(2, 1, 0, 5);
    slice.resize(24, 0xff);
    check(!Media::H264::sliceStructure(slice.data(), slice.size(), forged).found, "a 40-bit frame_num read is refused");
    forged.log2MaxFrameNum = 0x80000000u;
    check(!Media::H264::sliceStructure(slice.data(), slice.size(), forged).found, "a frame_num count past INT_MAX is refused");
}

} // namespace

int main()
{
    color();
    checkSpec("Main 3.2, 1280x720", { 77, 0x40, 32, 80, 45, 0 }, 1280, 720);
    checkSpec("High 4.2, 1920x1080", { 100, 0x00, 42, 120, 68, 4 }, 1920, 1080);
    checkSpec("Baseline 3.1, 640x360", { 66, 0xc0, 31, 40, 23, 4 }, 640, 360);
    checkSpec("Main 3.2, 1280x720, one reference frame, order count type 2", { 77, 0x40, 32, 80, 45, 0, 1, 2 }, 1280, 720);
    checkSpec("Main 4.0, 1920x1080 with a VUI, reorder 2", { 77, 0x40, 40, 120, 68, 4, 4, 0, 2 }, 1920, 1080);

    printf("Short and empty input\n");
    Media::H264::SequenceInfo info;
    const uint8_t shortSps[] = { 0x67, 0x64, 0x00 };
    check(!Media::H264::sequenceInfo(shortSps, sizeof(shortSps), info), "refuses an SPS cut before its level");
    check(!Media::H264::sequenceInfoIn(nullptr, 0, info), "finds nothing in no bytes");
    std::vector<uint8_t> noSps;
    appendNal(noSps, { 0x68, 0xce, 0x3c, 0x80 });
    check(!Media::H264::sequenceInfoIn(noSps.data(), noSps.size(), info), "finds nothing without an SPS");
    check(Media::H264::spsIn(noSps.data(), noSps.size()).empty(), "no SPS bytes without an SPS");

    checkPictureKinds();
    malformed();

    printf("%s\n", failures ? "FAILED" : "passed");
    return failures ? 1 : 0;
}
