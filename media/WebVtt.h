// An HLS subtitle segment, a WebVTT file of its own, read into its cues, and a cue written back as
// a block with times moved onto the player's timeline. Only the timing line gets read closely; the
// settings and the text go through as they came, for WebCore's own parser.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace Media::WebVtt {

struct Cue {
    std::string id;
    double start { 0 };
    double end { 0 };
    // What follows the end time on the timing line, "line:85% align:center", empty for none.
    std::string settings;
    // Its lines joined with \n, tags and all.
    std::string text;
};

struct Segment {
    // X-TIMESTAMP-MAP in the header: LOCAL in seconds and MPEGTS in 90 kHz ticks. Without one the
    // cue times are the playlist's own.
    bool hasMap { false };
    double local { 0 };
    uint64_t mpegts { 0 };
    std::vector<Cue> cues;
};

// False when it doesn't start with WEBVTT. A cue whose timing line doesn't read is left out.
bool parse(const std::string& text, Segment&);

// "01:02:03.456" or "02:03.456" in seconds, or -1.
double parseTimestamp(const std::string&);
// Always with hours. Negative times come out as 0.
std::string formatTimestamp(double seconds);

// The seconds to add to a segment's cue times to put them on the media's own clock, the one its
// PTS run on, given where that clock is now, near, so a map past the 33-bit wrap lands next to it.
// 0 without a map.
double mediaShift(const Segment&, double near);

// The cue as WebVTT's parser takes it, timed start to end, ending in a blank line.
std::string block(const Cue&, double start, double end);

} // namespace Media::WebVtt
