// Turns an H.264 clip file into the pictures a decoder is fed, one per frame or field, and adds up
// what the decoder did with them: what the SPS says, how many pictures and frames went in, what
// each cost, and whether an output picture has its two fields woven into rows.
//
// A clip is Annex B bytes, or an MP4 with one track whose samples are in its mdat box, which is
// unwrapped to Annex B first. A picture starts at each slice with first_mb_in_slice 0 and takes the
// parameter sets and SEI in front of it, so a PAFF stream's fields are two pictures each.

#pragma once

#include "H264.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace Media::ClipReport {

struct Picture {
    std::vector<uint8_t> data;
    H264::SliceStructure structure;
    bool keyframe { false };
};

struct Clip {
    bool hasSequence { false };
    H264::SequenceInfo sequence;
    std::vector<Picture> pictures;
};

// Annex B or MP4. False with error set when there's no SPS or no slice.
bool load(const uint8_t* data, size_t size, Clip& clip, std::string& error);

// An MP4's video samples as Annex B, parameter sets from its avcC first.
bool unwrapMp4(const uint8_t* data, size_t size, std::vector<uint8_t>& annexB);

struct Counts {
    // Every picture fed to the decoder.
    unsigned pictures { 0 };
    // Frame pictures, plus the fields in pairs of opposite parity. A field with no partner counts alone.
    unsigned frames { 0 };
    unsigned frameCoded { 0 };
    unsigned topFields { 0 };
    unsigned bottomFields { 0 };
    // Fields with no partner.
    unsigned unpaired { 0 };
};
Counts count(const Clip& clip);

// "profile 100 level 41 1920x1080 frame_mbs_only_flag 0 mb_adaptive_frame_field_flag 1 ..."
std::string describe(const H264::SequenceInfo& sequence);
// "a frame-coded, b top fields, c bottom fields, d frames, e unpaired"
std::string describe(const Counts& counts);
// "progressive", "MBAFF" (frame pictures in an interlaced SPS), "PAFF" (only field pictures) or
// "PAFF+frames".
const char* structureName(const H264::SequenceInfo& sequence, const Counts& counts);

struct Timing {
    unsigned count { 0 };
    double total { 0 };
    double longest { 0 };
    double shortest { 0 };
    void add(double ms);
    double average() const { return count ? total / count : 0; }
};

// Decode time per picture and per frame, where a frame's time is its two fields' together.
class Decode {
public:
    // One picture's decode call, in milliseconds.
    void add(const Picture& picture, double ms);
    // Ends the clip, so a first field waiting for its partner counts alone.
    void finish();
    const Timing& pictures() const { return m_pictures; }
    const Timing& frames() const { return m_frames; }
    std::string describe() const;

private:
    Timing m_pictures;
    Timing m_frames;
    bool m_waiting { false };
    bool m_waitingBottom { false };
    double m_waitingMs { 0 };
};

// How much more adjacent rows of a luma plane differ than rows two apart, over every row pair. About
// 1 or less in a picture of one moment, well over 1 when rows alternate between two moments, as a
// frame made of two fields of moving content does. 0 when there's nothing to compare.
double combRatio(const uint8_t* luma, int pitch, int width, int height);

} // namespace Media::ClipReport
