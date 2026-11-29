// Raw AAC frames in, 16-bit interleaved PCM out, through FFmpeg's AAC decoder. One decoder per
// stream, used from one thread at a time, since the engine's FFmpeg is built without threads.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct AVCodecContext;
struct AVFrame;
struct AVPacket;

namespace Media {

class AacDecoder {
public:
    AacDecoder() = default;
    ~AacDecoder();

    AacDecoder(const AacDecoder&) = delete;
    AacDecoder& operator=(const AacDecoder&) = delete;

    // config is the stream's AudioSpecificConfig, from the demuxer's track.
    bool open(const std::vector<uint8_t>& config);

    // Decodes one frame and appends its samples to pcm, channels interleaved. Returns false and
    // sets error() when the frame doesn't decode; the next one can still be given.
    bool decode(const uint8_t* frame, size_t size, std::vector<int16_t>& pcm);

    uint32_t sampleRate() const { return m_sampleRate; }
    uint32_t channels() const { return m_channels; }
    const std::string& error() const { return m_error; }

private:
    bool fail(const char* what, int code);

    AVCodecContext* m_context { nullptr };
    AVPacket* m_packet { nullptr };
    AVFrame* m_frame { nullptr };
    uint32_t m_sampleRate { 0 };
    uint32_t m_channels { 0 };
    std::string m_error;
};

} // namespace Media
