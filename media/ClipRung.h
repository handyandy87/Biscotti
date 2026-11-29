// What a clip's file may be for the console to play it: the rendition checks FfmpegBackend runs on
// a file it has opened, and the pick among a clip's renditions the page makes from the same
// numbers. A rendition fits when its height is within maxHeight (0 for no limit) and its pixels a
// second, width times height times frame rate, are within maxPixelRate (0 for no limit), the
// limit the streams' own variant pick uses. A frame rate that isn't known counts as 60. 1080p60 is
// 124 Mpx/s, which the decoder runs at about 56 pictures a second, and 720p60 is 55 Mpx/s, which
// it keeps up with whether or not the stream has B-frames.

#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace Media {

struct ClipRung {
    uint32_t width { 0 };
    uint32_t height { 0 };
    double frameRate { 0 };
    // The SPS's max_num_reorder_frames, -1 when it isn't known. 0 means no B-frames.
    int reorder { -1 };
};

struct ClipLimits {
    uint32_t maxHeight { 720 };
    double maxPixelRate { 70e6 };
};

inline double clipPixelRate(const ClipRung& rung)
{
    // A rung that gives no width is taken at 16:9.
    double width = rung.width ? rung.width : rung.height * 16.0 / 9.0;
    return width * rung.height * (rung.frameRate > 0 ? rung.frameRate : 60);
}

// Empty when the rung fits, else what's over: "1080 lines, over 720".
inline std::string clipRungOver(const ClipRung& rung, const ClipLimits& limits)
{
    char text[96];
    if (limits.maxHeight && rung.height > limits.maxHeight) {
        snprintf(text, sizeof(text), "%u lines, over %u", rung.height, limits.maxHeight);
        return text;
    }
    double rate = clipPixelRate(rung);
    if (limits.maxPixelRate > 0 && rate > limits.maxPixelRate) {
        snprintf(text, sizeof(text), "%.0f Mpx/s, over %.0f", rate / 1e6, limits.maxPixelRate / 1e6);
        return text;
    }
    return std::string();
}

// The index of the best rung that fits, tallest first and then the higher frame rate, or -1.
inline int pickClipRung(const std::vector<ClipRung>& rungs, const ClipLimits& limits)
{
    int best = -1;
    for (size_t index = 0; index < rungs.size(); ++index) {
        if (!clipRungOver(rungs[index], limits).empty())
            continue;
        if (best < 0 || rungs[index].height > rungs[best].height
            || (rungs[index].height == rungs[best].height && rungs[index].frameRate > rungs[best].frameRate))
            best = static_cast<int>(index);
    }
    return best;
}

// "1280x720 at 60 fps, 2 reordered" for the log.
inline std::string describeClipRung(const ClipRung& rung)
{
    char text[96];
    snprintf(text, sizeof(text), "%ux%u at %.0f fps, %s", rung.width, rung.height, rung.frameRate,
        rung.reorder < 0 ? "reorder unknown" : (rung.reorder ? "B-frames" : "no B-frames"));
    return text;
}

} // namespace Media
