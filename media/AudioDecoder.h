// Compressed audio packets in, planar float frames out, through whatever FFmpeg audio decoder the
// build has. Layouts up to 5.1 come out as the decoder gives them when the caller keeps the layout,
// for AX's mix rows to fold, and folded to stereo with the same rows otherwise, with the stream's
// own center and surround levels. With the level stage on, a kept layout that needs a fold is folded
// here instead, with Loudness.h's makeup, dialnorm gain and limiter, and comes out as stereo carrying
// the bus gains. Anything past 5.1 comes out downmixed to stereo by swresample,
// and a decoder that gives some other sample format comes out as planar float through it too. One
// decoder per stream, used from one thread at a time, since the engine's FFmpeg is built without
// threads.

#pragma once

#include "Demuxer.h"
#include "audio/Layout.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct AVCodec;
struct AVCodecContext;
struct AVCodecParameters;
struct AVFrame;
struct AVPacket;
struct SwrContext;

namespace Media {

struct AudioFrame {
    static constexpr int64_t NoPts = INT64_MIN;

    uint32_t sampleRate { 0 };
    uint32_t channels { 0 };
    // Samples a channel.
    uint32_t samples { 0 };
    // In the units of the packets' PTS, or NoPts when the packet had none.
    int64_t pts { NoPts };
    // Channel c's samples start at planes[c * samples].
    std::vector<float> planes;
    // What each plane is.
    Audio::Layout layout;

    const float* channel(uint32_t index) const { return planes.data() + static_cast<size_t>(index) * samples; }
};

class AudioDecoder {
public:
    AudioDecoder() = default;
    ~AudioDecoder();

    AudioDecoder(const AudioDecoder&) = delete;
    AudioDecoder& operator=(const AudioDecoder&) = delete;

    // Before open(): frames keep the decoder's layout up to 5.1, up to six channels, instead of
    // coming out folded to stereo.
    void keepLayout(bool keep) { m_keepLayout = keep; }
    // Before open(): what a kept layout that needs a fold gets, for a stereo or mono TV, and the
    // AC-3 decoder's dynamic range control.
    void foldLoud(const Audio::LoudnessSettings& settings)
    {
        m_loud = true;
        m_loudness = settings;
    }
    // Before open(), for a surround TV: a kept layout that needs a fold keeps its channels as they
    // are for the TV, and carries the GamePad's fold of them after them as two more planes, through
    // the same level stage. The decoder's dynamic range control stays as the TV gets it.
    void gamePadFold(const Audio::LoudnessSettings& settings)
    {
        m_padFold = true;
        m_loudness = settings;
    }

    // A stream's codecpar from avformat. With a time base, the packets' own, FFmpeg can move the
    // PTS past the priming samples it drops.
    bool open(const AVCodecParameters*, int timeBaseNum = 0, int timeBaseDen = 0);
    // An AVCodecID and the codec's config, such as AAC's AudioSpecificConfig from a demuxer's
    // track. sampleRate and channels are for codecs whose config doesn't carry them.
    bool open(int codecId, const std::vector<uint8_t>& extradata, uint32_t sampleRate = 0, uint32_t channels = 0);
    // The same for a demuxer's codec.
    bool open(AudioCodec, const std::vector<uint8_t>& extradata, uint32_t sampleRate = 0, uint32_t channels = 0);

    // Decodes one packet and appends the frames it gives, often one, sometimes none. Returns false
    // and sets error() when the packet doesn't decode; the next one can still be given.
    bool decode(const AVPacket*, std::vector<AudioFrame>& frames);
    // skipStart and skipEnd are samples to drop from the front and the end of what this packet
    // decodes to, a Sample's priming and padding.
    bool decode(const uint8_t* data, size_t size, int64_t pts, std::vector<AudioFrame>& frames, uint32_t skipStart = 0,
        uint32_t skipEnd = 0);

    // Appends what the decoder still holds at the end of the stream, then readies it for another
    // run of packets, such as after a seek.
    bool flush(std::vector<AudioFrame>& frames);

    // What the frames come out as. Some decoders know it at open, and all of them once the first
    // frame is out.
    uint32_t sampleRate() const { return m_sampleRate; }
    uint32_t channels() const { return m_channels; }
    // The last frame's layout.
    const Audio::Layout& layout() const { return m_layout; }
    // Whether the last frame came through the level stage, for the TV and GamePad or the GamePad's
    // own planes, and a line with its coefficients, gains and trim.
    bool folded() const { return m_folded; }
    std::string foldNote() const;
    // Samples the limiter has turned down so far, and the lowest gain it went to.
    uint64_t limited() const { return m_limiter.limited(); }
    float limiterLowest() const { return m_limiter.lowestGain(); }
    const std::string& error() const { return m_error; }

private:
    bool start(const AVCodec*);
    bool send(const AVPacket*, std::vector<AudioFrame>&);
    bool convert(std::vector<AudioFrame>&);
    // m_frame through swresample into planar float, as stereo or in its own layout, at
    // m_converted with samples a channel.
    bool resample(bool stereo, int& samples);
    bool fail(const char* what, int code);

    AVCodecContext* m_context { nullptr };
    AVPacket* m_packet { nullptr };
    AVFrame* m_frame { nullptr };
    SwrContext* m_resampler { nullptr };
    // What m_resampler was set up for, so it's made again when a frame changes any of them.
    int m_resamplerFormat { -1 };
    int m_resamplerRate { 0 };
    uint64_t m_resamplerLayout { 0 };
    int m_resamplerChannels { 0 };
    bool m_resamplerStereo { false };
    std::vector<float> m_converted;
    bool m_keepLayout { false };
    // AUDIO_LFE_MIX, read at open.
    bool m_lfeMix { false };
    bool m_loud { false };
    bool m_padFold { false };
    Audio::LoudnessSettings m_loudness;
    bool m_ac3 { false };
    // The last dialnorm read from a packet, 0 before one.
    int m_dialnorm { 0 };
    bool m_folded { false };
    // The last frame's fold went to the GamePad's own planes.
    bool m_padFolded { false };
    float m_makeup { 1 };
    Audio::Limiter m_limiter;
    Audio::Layout m_foldSource;
    std::vector<float> m_fold;
    Audio::Layout m_layout;
    uint32_t m_sampleRate { 0 };
    uint32_t m_channels { 0 };
    std::string m_error;
};

} // namespace Media
