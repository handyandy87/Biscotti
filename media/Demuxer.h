// What the player's demuxers have in common: bytes of a stream in, in chunks of any size, and each
// track's samples out with their times. H.264 comes out as Annex B with the SPS and PPS in front
// of every keyframe, ready for the Wii U's decoder, AAC as raw frames alongside the
// AudioSpecificConfig a decoder needs, and AC-3 and E-AC-3 as whole sync frames.

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace Media {

enum class AudioCodec {
    Aac,
    Mp3,
    Ac3,
    Eac3,
    Opus,
    Flac,
    Vorbis,
};

// Opus, FLAC and Vorbis are off until PLAYER_AUDIO_FORMATS says otherwise: with it unset or not
// positive, a demuxer reports their tracks as ones that aren't played and nothing answers yes for
// them, which is how the app behaved before they were in.
inline bool audioFormatsOn()
{
    const char* value = std::getenv("PLAYER_AUDIO_FORMATS");
    return value && std::atoi(value) > 0;
}

// A codec's name as FFmpeg's decoder has it, and as people write it, for log lines.
inline const char* codecName(AudioCodec codec)
{
    switch (codec) {
    case AudioCodec::Mp3:
        return "mp3";
    case AudioCodec::Ac3:
        return "ac3";
    case AudioCodec::Eac3:
        return "eac3";
    case AudioCodec::Opus:
        return "opus";
    case AudioCodec::Flac:
        return "flac";
    case AudioCodec::Vorbis:
        return "vorbis";
    default:
        return "aac";
    }
}

inline const char* codecLabel(AudioCodec codec)
{
    switch (codec) {
    case AudioCodec::Mp3:
        return "MP3";
    case AudioCodec::Ac3:
        return "AC-3";
    case AudioCodec::Eac3:
        return "E-AC-3";
    case AudioCodec::Opus:
        return "Opus";
    case AudioCodec::Flac:
        return "FLAC";
    case AudioCodec::Vorbis:
        return "Vorbis";
    default:
        return "AAC";
    }
}

// H.264 goes to the console's decoder and anything else to a software one. H.264 stays first, so
// a codec left at its zero value is H.264.
enum class VideoCodec {
    H264,
    Mpeg2,
};

inline const char* codecLabel(VideoCodec codec)
{
    switch (codec) {
    case VideoCodec::Mpeg2:
        return "MPEG-2";
    default:
        return "H.264";
    }
}

enum class TrackKind {
    Video,
    Audio,
    Other,
};

struct Track {
    uint32_t id { 0 };
    TrackKind kind { TrackKind::Other };
    uint32_t timescale { 0 };

    // The video's codec, and for H.264 the size of each NAL unit's length in a sample, and the SPS
    // and PPS from avcC as Annex B.
    VideoCodec videoCodec { VideoCodec::H264 };
    uint32_t width { 0 };
    uint32_t height { 0 };
    uint32_t nalLengthSize { 0 };
    std::vector<uint8_t> parameterSets;
    // Frames a second when the container says, 0 when it doesn't. Only FfmpegDemuxer fills it.
    double frameRate { 0 };

    // AAC: the AudioSpecificConfig from esds, and what it says. MP3 only comes from FfmpegDemuxer,
    // with no config, and so do AC-3 and E-AC-3, which carry theirs in every frame.
    AudioCodec audioCodec { AudioCodec::Aac };
    std::vector<uint8_t> audioConfig;
    uint32_t audioObjectType { 0 };
    uint32_t sampleRate { 0 };
    uint32_t channels { 0 };
    // The track's language as the container writes it ("eng", "fra"), empty when it doesn't, and
    // whether the container marks it the one to play. Only FfmpegDemuxer fills them.
    std::string language;
    bool isDefault { false };

    // trex's defaults, for fragments that leave them out.
    uint32_t defaultDuration { 0 };
    uint32_t defaultSize { 0 };
    uint32_t defaultFlags { 0 };
};

struct Sample {
    uint32_t trackId { 0 };
    // In the track's timescale.
    int64_t decodeTime { 0 };
    int64_t presentationTime { 0 };
    uint32_t duration { 0 };
    bool keyframe { false };
    std::vector<uint8_t> data;
    // Samples the decoder drops from the front and the end of this one's output, the priming and
    // padding the container names. Only FfmpegDemuxer fills them in.
    uint32_t skipStart { 0 };
    uint32_t skipEnd { 0 };
};

class Demuxer {
public:
    using SampleHandler = std::function<void(Sample&&)>;

    virtual ~Demuxer() = default;

    // Takes the next bytes of the stream. Returns false once the stream has something it can't
    // read, and error() says what.
    virtual bool append(const uint8_t* data, size_t size) = 0;
    // A segment ended: anything held back waiting for more goes out.
    virtual void flush() { }

    virtual const std::vector<Track>& tracks() const = 0;
    virtual const Track* track(uint32_t id) const = 0;
    virtual const std::string& error() const = 0;
    // What the stream had that's worth a log line, like a track it leaves out, since the last call.
    virtual std::vector<std::string> takeNotes() { return { }; }
};

} // namespace Media
