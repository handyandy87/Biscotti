// What navigator.mediaCapabilities.decodingInfo answers, as plain values so a Mac test can walk it.
// Supported comes from the same table as canPlayType and isTypeSupported. Smooth is the video
// decoder's pixel rate, and power efficient means the console's own H.264 decoder does the video.
// Audio on its own is smooth and power efficient, the way other browsers answer it.

#pragma once

#include "DecoderFit.h"
#include "SupportAnswer.h"

#include <string>
#include <vector>

namespace Media {

// One content type, split like SupportAnswer's rows: container lower-cased, codecs trimmed.
struct CapabilitiesStream {
    std::string container;
    std::vector<std::string> codecs;
};

struct CapabilitiesRequest {
    bool mediaSource = false;
    bool hasVideo = false;
    CapabilitiesStream video;
    unsigned width = 0;
    unsigned height = 0;
    double framerate = 0;
    bool hasAudio = false;
    CapabilitiesStream audio;
};

struct CapabilitiesAnswer {
    bool supported = false;
    bool smooth = false;
    bool powerEfficient = false;
};

// Pixels a second the decoder keeps up with: 1080p30 fits, 1080p60 doesn't.
constexpr double kSmoothPixelRate = 70e6;
// The same for MPEG-2, which FFmpeg decodes on the CPU: standard definition at 25 fps, 720x576.
constexpr double kSoftwareSmoothPixelRate = 720.0 * 576 * 25;
// FFmpeg's MPEG-2 path takes up to 1920x1088. H.264 takes what fits the console decoder's block,
// so a portrait 720x1280 does and 1080x1920 doesn't.
constexpr unsigned kMaxWidth = 1920;
constexpr unsigned kMaxHeight = 1088;

inline bool streamSupported(const CapabilitiesStream& stream, bool mediaSource, DecoderLookup hasAudio, VideoLookup hasVideo)
{
    auto answer = mediaSource ? mediaSourceAnswer(stream.container, stream.codecs)
                              : elementAnswer(stream.container, stream.codecs, hasAudio, hasVideo);
    return answer != Support::No;
}

inline bool isAvc(const std::string& codec)
{
    return codec.size() > 5 && (!codec.compare(0, 5, "avc1.") || !codec.compare(0, 5, "avc3."));
}

// HLS names no codec up front, and the console's decoder takes the H.264 in it. So does MP4 with
// no codec named, since the MP4 demuxer takes nothing else. An MPEG stream with none named may be
// MPEG-2.
inline bool videoIsAvc(const CapabilitiesStream& video)
{
    bool avc = isHlsContainer(video.container) || (video.codecs.empty() && !isMpegContainer(video.container));
    for (auto& codec : video.codecs) {
        if (isAvc(codec))
            avc = true;
    }
    return avc;
}

inline CapabilitiesAnswer capabilitiesAnswer(const CapabilitiesRequest& request, DecoderLookup hasAudio, VideoLookup hasVideo)
{
    CapabilitiesAnswer out;
    if (!request.hasVideo && !request.hasAudio)
        return out;
    bool avc = request.hasVideo && videoIsAvc(request.video);
    if (request.hasVideo) {
        bool fits = avc ? decoderFitOver(request.width, request.height, kHardwareDecoderBlock.textures, 0, kHardwareDecoderBlock).empty()
                        : request.width <= kMaxWidth && request.height <= kMaxHeight;
        if (!fits)
            return out;
        if (!streamSupported(request.video, request.mediaSource, hasAudio, hasVideo))
            return out;
    }
    if (request.hasAudio && !streamSupported(request.audio, request.mediaSource, hasAudio, hasVideo))
        return out;
    out.supported = true;
    if (!request.hasVideo) {
        out.smooth = true;
        out.powerEfficient = true;
        return out;
    }
    double pixelRate = double(request.width) * request.height * request.framerate;
    out.smooth = pixelRate <= (avc ? kSmoothPixelRate : kSoftwareSmoothPixelRate);
    out.powerEfficient = avc;
    return out;
}

} // namespace Media
