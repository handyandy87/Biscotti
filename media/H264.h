// H.264 in Annex B: walking its NAL units, and what an SPS says about the picture size, after
// cropping, the profile and level, and what a decoder has to hold for it.

#pragma once

#include "PictureKind.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace Media::H264 {

// Calls visit with each NAL unit's type, bytes and length.
void eachNal(const uint8_t* data, size_t size, const std::function<void(uint8_t type, const uint8_t* unit, size_t length)>& visit);

// From an SPS NAL unit, its header byte included.
bool pictureSize(const uint8_t* sps, size_t length, uint32_t& width, uint32_t& height);

// The picture size of the last SPS in Annex B bytes, which is the one a decoder goes by when a
// keyframe carries its own after the stream's.
bool pictureSizeIn(const uint8_t* data, size_t size, uint32_t& width, uint32_t& height);

// The three bytes after an SPS's header byte, and what the rest of it says when it reads through.
struct SequenceInfo {
    uint8_t profile { 0 };
    // constraint_set0..5 flags in the top six bits, reserved bits below.
    uint8_t constraints { 0 };
    uint8_t level { 0 };
    // Whether the fields below read.
    bool parsed { false };
    uint32_t width { 0 };
    uint32_t height { 0 };
    // max_num_ref_frames and pic_order_cnt_type.
    uint32_t refs { 0 };
    uint32_t orderType { 0 };
    // The VUI's max_num_reorder_frames, -1 when it doesn't say.
    int reorder { -1 };
    // frame_mbs_only_flag, and mb_adaptive_frame_field_flag, which only an SPS with the first at 0
    // carries.
    bool framesOnly { true };
    bool mbaff { false };
    // log2_max_frame_num_minus4 plus 4, and separate_colour_plane_flag, which a slice header's
    // layout depends on.
    uint32_t log2MaxFrameNum { 4 };
    bool separatePlanes { false };
    // The VUI's video_full_range_flag and matrix_coefficients, -1 for each it doesn't say.
    int fullRange { -1 };
    int matrix { -1 };
};

// From an SPS NAL unit, its header byte included. False only when it stops before the level.
bool sequenceInfo(const uint8_t* sps, size_t length, SequenceInfo& info);

// The first SPS in Annex B bytes.
bool sequenceInfoIn(const uint8_t* data, size_t size, SequenceInfo& info);

// The last SPS's matrix_coefficients and video_full_range_flag in Annex B bytes, -1 for each its VUI
// doesn't say. False with no SPS, or one that stops before its VUI.
bool colorIn(const uint8_t* data, size_t size, int& matrix, int& fullRange);

// The bytes of the last SPS in Annex B bytes, its header byte included, or none.
std::vector<uint8_t> spsIn(const uint8_t* data, size_t size);

using Media::PictureKind;

// What the first coded slice of an access unit says about its picture: found once a coded slice
// is there, reference while nal_ref_idc isn't 0, and the type from slice_type. A picture with
// nal_ref_idc 0 can be left out, since frame_num only moves on after a reference picture. Reads
// only as far as the first slice's type, so it costs next to nothing on a keyframe.
PictureKind pictureKind(const uint8_t* data, size_t size);

// What a coded slice NAL unit says about its picture's structure, given its stream's SPS.
struct SliceStructure {
    bool found { false };
    uint32_t firstMb { 0 };
    // field_pic_flag, and bottom_field_flag when it's set. A stream with frame_mbs_only_flag set
    // has neither.
    bool field { false };
    bool bottom { false };
};

// From a slice NAL unit of type 1 or 5, its header byte included.
SliceStructure sliceStructure(const uint8_t* unit, size_t length, const SequenceInfo& sequence);

} // namespace Media::H264
