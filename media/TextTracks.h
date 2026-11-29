// Subtitles and captions a player turns up itself, an HLS stream's WebVTT renditions or the 608
// captions in its H.264, as WebCore's media element takes them for its in-band text tracks.
#pragma once

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace Media {

struct TextTrack {
    // Format says how its cues come: WebVTT cue blocks, or finished text that can change while
    // it's up.
    enum class Format { WebVtt, Text };
    // What showTextTrack() takes.
    int id { 0 };
    Format format { Format::WebVtt };
    // Closed captions rather than subtitles.
    bool captions { false };
    std::string label;
    std::string language;
    bool isDefault { false };
    bool forced { false };

    bool operator==(const TextTrack& other) const
    {
        return id == other.id && format == other.format && captions == other.captions && label == other.label
            && language == other.language && isDefault == other.isDefault && forced == other.forced;
    }
};

struct TextCue {
    int track { 0 };
    // A WebVTT track's cue as a block in WebVTT's own syntax, its times on the player's timeline,
    // ending in a blank line.
    std::string block;
    // A Text track's cue: id comes again when it changes, end is infinity while it stays up, and
    // line is where its first row sits, in percent of the picture's height from the top, NaN for
    // the bottom.
    uint64_t id { 0 };
    double start { 0 };
    double end { INFINITY };
    std::string text;
    double line { NAN };
};

} // namespace Media
