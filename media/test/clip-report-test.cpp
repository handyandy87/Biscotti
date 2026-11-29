// Checks ClipReport on streams built from the H.264 syntax: an SPS with frame_mbs_only_flag and
// mb_adaptive_frame_field_flag, slices with field_pic_flag and bottom_field_flag, and the picture
// split, field pairing, per-frame decode time, MP4 unwrapping and row-weave measure that follow.
//
//   clip-report-test              the synthetic checks
//   clip-report-test FILE...      also prints each file's SPS flags, slice structure counts and the
//                                 picture structure name, for the clips staged for playertest
//
// Exits 1 on any failure.

#include "ClipReport.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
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
    std::vector<uint8_t> finish()
    {
        bit(1);
        return m_bytes;
    }

private:
    std::vector<uint8_t> m_bytes;
    size_t m_used { 0 };
};

std::vector<uint8_t> escape(uint8_t header, const std::vector<uint8_t>& rbsp)
{
    std::vector<uint8_t> unit { header };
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

// High profile level 4.1, 1920x1088 with no cropping (68 macroblock rows, 34 in map units when
// frame_mbs_only_flag is 0), log2_max_frame_num_minus4 of 2.
std::vector<uint8_t> buildSps(bool framesOnly, bool mbaff)
{
    BitWriter writer;
    writer.bits(100, 8);
    writer.bits(0, 8);
    writer.bits(41, 8);
    writer.ue(0);
    writer.ue(1);
    writer.ue(0);
    writer.ue(0);
    writer.bit(0);
    writer.bit(0);
    writer.ue(2);
    writer.ue(0);
    writer.ue(4);
    writer.ue(2);
    writer.bit(0);
    writer.ue(119);
    writer.ue(framesOnly ? 67 : 33);
    writer.bit(framesOnly);
    if (!framesOnly)
        writer.bit(mbaff);
    writer.bit(1);
    writer.bit(0);
    writer.bit(0);
    return escape(0x67, writer.finish());
}

// A slice of type I or P with frame_num in 6 bits, then the field flags when the SPS has them.
std::vector<uint8_t> buildSlice(bool idr, unsigned firstMb, unsigned frameNum, bool framesOnly, bool field, bool bottom)
{
    BitWriter writer;
    writer.ue(firstMb);
    writer.ue(idr ? 7 : 5);
    writer.ue(0);
    writer.bits(frameNum, 6);
    if (!framesOnly) {
        writer.bit(field);
        if (field)
            writer.bit(bottom);
    }
    writer.bits(0x2a, 6);
    return escape(idr ? 0x65 : 0x41, writer.finish());
}

void appendNal(std::vector<uint8_t>& out, const std::vector<uint8_t>& unit)
{
    const uint8_t startCode[] = { 0, 0, 0, 1 };
    out.insert(out.end(), startCode, startCode + 4);
    out.insert(out.end(), unit.begin(), unit.end());
}

const std::vector<uint8_t> kPps { 0x68, 0xce, 0x3c, 0x80 };

void put32(std::vector<uint8_t>& out, uint32_t value)
{
    for (int shift = 24; shift >= 0; shift -= 8)
        out.push_back(static_cast<uint8_t>(value >> shift));
}

void putBox(std::vector<uint8_t>& out, const char* type, const std::vector<uint8_t>& body)
{
    put32(out, static_cast<uint32_t>(8 + body.size()));
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), body.begin(), body.end());
}

void checkStructure()
{
    printf("slice structure\n");
    auto sps = buildSps(false, true);
    Media::H264::SequenceInfo info;
    check(Media::H264::sequenceInfo(sps.data(), sps.size(), info) && info.parsed, "reads the interlaced SPS");
    check(!info.framesOnly && info.mbaff, "frame_mbs_only_flag 0, mb_adaptive_frame_field_flag 1");
    check(info.width == 1920 && info.height == 1088, "height doubles with frame_mbs_only_flag 0");
    check(info.log2MaxFrameNum == 6, "log2_max_frame_num");
    auto spsFrames = buildSps(true, false);
    Media::H264::SequenceInfo frames;
    check(Media::H264::sequenceInfo(spsFrames.data(), spsFrames.size(), frames) && frames.framesOnly && !frames.mbaff, "progressive SPS flags");

    auto top = buildSlice(true, 0, 0, false, true, false);
    auto bottom = buildSlice(false, 0, 0, false, true, true);
    auto frame = buildSlice(false, 0, 1, false, false, false);
    auto later = buildSlice(false, 5, 1, false, true, true);
    auto a = Media::H264::sliceStructure(top.data(), top.size(), info);
    check(a.found && a.field && !a.bottom && !a.firstMb, "top field");
    auto b = Media::H264::sliceStructure(bottom.data(), bottom.size(), info);
    check(b.found && b.field && b.bottom, "bottom field");
    auto c = Media::H264::sliceStructure(frame.data(), frame.size(), info);
    check(c.found && !c.field && !c.bottom, "frame picture in an interlaced SPS");
    auto d = Media::H264::sliceStructure(later.data(), later.size(), info);
    check(d.found && d.firstMb == 5, "first_mb_in_slice");
    auto progressive = buildSlice(false, 0, 1, true, false, false);
    check(!Media::H264::sliceStructure(progressive.data(), progressive.size(), frames).field, "no field flags in a progressive stream");
    check(!Media::H264::sliceStructure(top.data(), 1, info).found, "a cut-off slice is refused");
}

// Top/bottom field pairs, then frame pictures, each slice picture in two slices.
void checkPaff()
{
    printf("PAFF stream\n");
    std::vector<uint8_t> stream;
    appendNal(stream, buildSps(false, false));
    appendNal(stream, kPps);
    appendNal(stream, buildSlice(true, 0, 0, false, true, false));
    appendNal(stream, buildSlice(true, 10, 0, false, true, false));
    appendNal(stream, buildSlice(false, 0, 0, false, true, true));
    appendNal(stream, { 0x06, 0x01, 0x01, 0x80 });
    appendNal(stream, buildSlice(false, 0, 1, false, true, false));
    appendNal(stream, buildSlice(false, 0, 1, false, true, true));
    appendNal(stream, buildSlice(false, 0, 2, false, false, false));
    appendNal(stream, buildSlice(false, 0, 3, false, true, true));

    Media::ClipReport::Clip clip;
    std::string error;
    check(Media::ClipReport::load(stream.data(), stream.size(), clip, error), "loads");
    check(clip.pictures.size() == 6, "six pictures: four fields, a frame, a lone field");
    check(clip.pictures[0].keyframe && !clip.pictures[1].keyframe, "the IDR is the first picture's");
    check(clip.pictures[0].data.size() > clip.pictures[1].data.size(), "the first picture takes both its slices and the parameter sets");
    check(clip.pictures[2].data.size() > clip.pictures[3].data.size() + 7 && clip.pictures[2].structure.field, "SEI goes with the picture after it");
    auto counts = Media::ClipReport::count(clip);
    check(counts.topFields == 2 && counts.bottomFields == 3 && counts.frameCoded == 1, "field and frame counts");
    check(counts.frames == 4 && counts.unpaired == 1, "frames pair fields of opposite parity, one field left alone");
    check(!strcmp(Media::ClipReport::structureName(clip.sequence, counts), "PAFF+frames"), "named PAFF+frames");

    Media::ClipReport::Decode decode;
    double times[] = { 10, 6, 7, 5, 4, 3 };
    for (size_t index = 0; index < clip.pictures.size(); ++index)
        decode.add(clip.pictures[index], times[index]);
    decode.finish();
    check(decode.pictures().count == 6 && decode.frames().count == 4, "six pictures and four frames timed");
    check(decode.frames().total == 35 && decode.frames().longest == 16 && decode.frames().shortest == 3, "a pair's frame time is both fields' together");
    check(decode.pictures().average() == 35.0 / 6 && decode.pictures().shortest == 3, "picture timing");
}

void checkMbaffAndMp4()
{
    printf("MBAFF stream in an MP4\n");
    auto sps = buildSps(false, true);
    std::vector<uint8_t> annexB;
    appendNal(annexB, sps);
    appendNal(annexB, kPps);
    appendNal(annexB, buildSlice(true, 0, 0, false, false, false));
    appendNal(annexB, buildSlice(false, 0, 1, false, false, false));

    std::vector<uint8_t> record { 1, sps[1], sps[2], sps[3], 0xff, 0xe1 };
    record.push_back(static_cast<uint8_t>(sps.size() >> 8));
    record.push_back(static_cast<uint8_t>(sps.size()));
    record.insert(record.end(), sps.begin(), sps.end());
    record.push_back(1);
    record.push_back(0);
    record.push_back(static_cast<uint8_t>(kPps.size()));
    record.insert(record.end(), kPps.begin(), kPps.end());
    std::vector<uint8_t> moov;
    putBox(moov, "avcC", record);
    std::vector<uint8_t> samples;
    for (auto& unit : { buildSlice(true, 0, 0, false, false, false), buildSlice(false, 0, 1, false, false, false) }) {
        put32(samples, static_cast<uint32_t>(unit.size()));
        samples.insert(samples.end(), unit.begin(), unit.end());
    }
    std::vector<uint8_t> file;
    putBox(file, "ftyp", { 'i', 's', 'o', 'm', 0, 0, 0, 0 });
    putBox(file, "moov", moov);
    putBox(file, "mdat", samples);

    Media::ClipReport::Clip fromMp4;
    Media::ClipReport::Clip fromAnnexB;
    std::string error;
    check(Media::ClipReport::load(file.data(), file.size(), fromMp4, error), "loads the MP4");
    check(Media::ClipReport::load(annexB.data(), annexB.size(), fromAnnexB, error), "loads the Annex B");
    check(fromMp4.pictures.size() == 2 && fromAnnexB.pictures.size() == 2, "two pictures each");
    check(fromMp4.pictures[0].data == fromAnnexB.pictures[0].data && fromMp4.pictures[1].data == fromAnnexB.pictures[1].data,
        "the MP4 gives the same bytes as Annex B");
    auto counts = Media::ClipReport::count(fromMp4);
    check(counts.frameCoded == 2 && !counts.topFields, "frame pictures");
    check(!strcmp(Media::ClipReport::structureName(fromMp4.sequence, counts), "MBAFF"), "named MBAFF");
    check(Media::ClipReport::describe(fromMp4.sequence).find("frame_mbs_only_flag 0 mb_adaptive_frame_field_flag 1") != std::string::npos,
        "the description carries both flags");

    std::vector<uint8_t> none;
    Media::ClipReport::Clip bad;
    check(!Media::ClipReport::load(none.data(), 0, bad, error), "an empty file is refused");
    std::vector<uint8_t> noSlices;
    appendNal(noSlices, sps);
    check(!Media::ClipReport::load(noSlices.data(), noSlices.size(), bad, error) && error == "no slices", "an SPS with no slices is refused");
}

void checkComb()
{
    printf("row weave\n");
    const int width = 64, height = 32;
    std::vector<uint8_t> smooth(width * height), woven(width * height), shifted(width * height);
    for (int row = 0; row < height; ++row) {
        for (int column = 0; column < width; ++column) {
            smooth[row * width + column] = (column / 8) % 2 ? 200 : 40;
            // Even rows a bar pattern at one moment, odd rows the same bars moved over four columns.
            woven[row * width + column] = ((column + (row % 2) * 4) / 8) % 2 ? 200 : 40;
            shifted[row * width + column] = (column / 8) % 2 ? 200 : 40;
        }
    }
    check(Media::ClipReport::combRatio(smooth.data(), width, width, height) <= 1.0, "one moment reads at 1 or less");
    check(Media::ClipReport::combRatio(woven.data(), width, width, height) > 2.0, "fields from two moments woven into rows read well over 1");
    check(Media::ClipReport::combRatio(nullptr, width, width, height) == 0, "no plane reads 0");
}

std::vector<uint8_t> readFile(const char* path)
{
    std::ifstream file(path, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(file), { });
}

void reportFile(const char* path)
{
    printf("%s\n", path);
    auto bytes = readFile(path);
    Media::ClipReport::Clip clip;
    std::string error;
    if (!Media::ClipReport::load(bytes.data(), bytes.size(), clip, error)) {
        printf("  no report: %s\n", error.c_str());
        failures++;
        return;
    }
    auto counts = Media::ClipReport::count(clip);
    printf("  %s\n  %s\n  %s: %s\n", Media::ClipReport::describe(clip.sequence).c_str(), Media::ClipReport::describe(counts).c_str(),
        "structure", Media::ClipReport::structureName(clip.sequence, counts));
    printf("  field_pic_flag set on %u of %u pictures\n", counts.topFields + counts.bottomFields, counts.pictures);
}

} // namespace

int main(int argc, char** argv)
{
    checkStructure();
    checkPaff();
    checkMbaffAndMp4();
    checkComb();
    for (int index = 1; index < argc; ++index)
        reportFile(argv[index]);
    printf(failures ? "%d failed\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
