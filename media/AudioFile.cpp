// The decoding in AudioFile.h.

#include "AudioFile.h"

#include "AudioDecoder.h"
#include "FfmpegDemuxer.h"

extern "C" {
#include <libavcodec/codec_id.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
}

#include <algorithm>
#include <cstring>
#include <utility>

namespace Media {

namespace {

constexpr uint32_t kMaxWavChannels = 32;
// The rates an AudioBuffer takes. A WAV far below the output's rate resamples to a buffer that
// many times bigger, so a tiny file claiming 1 Hz would ask for gigabytes.
constexpr uint32_t kMinWavRate = 3000;
constexpr uint32_t kMaxWavRate = 768000;
// The float samples, every channel counted, one file decodes to at most: 128 MiB, about 5.8
// minutes of stereo at 48 kHz. A WAV's own samples count too while it's resampled.
constexpr uint64_t kMaxDecodedSamples = 32 * 1024 * 1024;
const char* const kOverBudget = "the decoded audio would be over 128 MB";

// Whether channels can take frames more of each channel and stay in kMaxDecodedSamples.
bool fits(const std::vector<std::vector<float>>& channels, uint64_t frames)
{
    uint64_t have = channels.empty() ? 0 : channels[0].size();
    return frames <= kMaxDecodedSamples && (have + frames) * channels.size() <= kMaxDecodedSamples;
}

uint32_t le16(const uint8_t* at)
{
    return uint32_t(at[0]) | uint32_t(at[1]) << 8;
}

uint32_t le32(const uint8_t* at)
{
    return le16(at) | le16(at + 2) << 16;
}

bool failWith(std::string& error, std::string message)
{
    error = std::move(message);
    return false;
}

std::string avError(const char* what, int code)
{
    char text[AV_ERROR_MAX_STRING_SIZE] = { };
    av_strerror(code, text, sizeof(text));
    return std::string(what) + ": " + text;
}

// A rate change for planar float that takes its input a piece at a time and appends what comes
// out to the channels it's given.
class Resampler {
public:
    ~Resampler() { swr_free(&m_context); }

    bool open(uint32_t channels, uint32_t from, uint32_t to, std::string& error)
    {
        AVChannelLayout layout;
        av_channel_layout_default(&layout, static_cast<int>(channels));
        int code = swr_alloc_set_opts2(&m_context, &layout, AV_SAMPLE_FMT_FLTP, static_cast<int>(to), &layout, AV_SAMPLE_FMT_FLTP,
            static_cast<int>(from), 0, nullptr);
        av_channel_layout_uninit(&layout);
        if (code >= 0)
            code = swr_init(m_context);
        if (code < 0)
            return failWith(error, avError("swresample", code));
        m_out.resize(channels);
        return true;
    }

    // Null input flushes what the filter still holds.
    bool convert(const float* const* input, uint32_t frames, std::vector<std::vector<float>>& channels, std::string& error)
    {
        int room = swr_get_out_samples(m_context, static_cast<int>(frames));
        if (room < 0)
            return failWith(error, avError("swresample", room));
        if (!fits(channels, static_cast<uint64_t>(room) + 1))
            return failWith(error, kOverBudget);
        std::vector<uint8_t*> pointers(m_out.size());
        for (size_t channel = 0; channel < m_out.size(); ++channel) {
            m_out[channel].resize(static_cast<size_t>(room) + 1);
            pointers[channel] = reinterpret_cast<uint8_t*>(m_out[channel].data());
        }
        int made = swr_convert(m_context, pointers.data(), room + 1, reinterpret_cast<const uint8_t* const*>(input), static_cast<int>(frames));
        if (made < 0)
            return failWith(error, avError("swresample", made));
        for (size_t channel = 0; channel < m_out.size(); ++channel)
            channels[channel].insert(channels[channel].end(), m_out[channel].begin(), m_out[channel].begin() + made);
        return true;
    }

private:
    SwrContext* m_context { nullptr };
    std::vector<std::vector<float>> m_out;
};

// One channel's samples into float, from little-endian PCM or float.
float wavSample(const uint8_t* at, uint32_t bits, bool isFloat)
{
    if (isFloat) {
        if (bits == 64) {
            uint64_t word = uint64_t(le32(at)) | uint64_t(le32(at + 4)) << 32;
            double value;
            std::memcpy(&value, &word, sizeof(value));
            return static_cast<float>(value);
        }
        uint32_t word = le32(at);
        float value;
        std::memcpy(&value, &word, sizeof(value));
        return value;
    }
    switch (bits) {
    case 8:
        return (static_cast<int>(at[0]) - 128) / 128.0f;
    case 16:
        return static_cast<int16_t>(le16(at)) / 32768.0f;
    case 24:
        return static_cast<int32_t>(uint32_t(at[0]) << 8 | uint32_t(at[1]) << 16 | uint32_t(at[2]) << 24) / 2147483648.0f;
    default:
        return static_cast<int32_t>(le32(at)) / 2147483648.0f;
    }
}

bool decodeCompressed(const uint8_t* data, size_t size, uint32_t sampleRate, DecodedAudio& audio, std::string& error)
{
    auto readAt = [data, size](int64_t offset, uint8_t* buffer, size_t count) -> int64_t {
        if (offset < 0)
            return -1;
        if (static_cast<uint64_t>(offset) >= size)
            return 0;
        size_t copied = std::min(count, size - static_cast<size_t>(offset));
        std::memcpy(buffer, data + offset, copied);
        return static_cast<int64_t>(copied);
    };

    AudioDecoder decoder;
    Resampler resampler;
    bool resampling = false;
    const Track* track = nullptr;
    uint32_t fileRate = 0;
    std::vector<AudioFrame> frames;
    std::vector<float> mixed;
    unsigned badPackets = 0;
    std::string packetError;
    std::string stop;

    // Appends a decoded frame with the first frame's channels, at the rate asked for.
    auto append = [&](const AudioFrame& frame) {
        if (!frame.samples)
            return true;
        if (audio.channels.empty()) {
            fileRate = frame.sampleRate;
            audio.sampleRate = sampleRate ? sampleRate : fileRate;
            audio.channels.resize(frame.channels);
            resampling = fileRate != audio.sampleRate;
            if (resampling && !resampler.open(frame.channels, fileRate, audio.sampleRate, stop))
                return false;
        }
        if (frame.sampleRate != fileRate) {
            stop = "the file changes its sample rate partway";
            return false;
        }
        // An MP3 can go between mono and stereo from one frame to the next. AudioDecoder gives
        // two channels at most.
        size_t channels = audio.channels.size();
        std::vector<const float*> input(channels);
        if (frame.channels == channels) {
            for (size_t channel = 0; channel < channels; ++channel)
                input[channel] = frame.channel(static_cast<uint32_t>(channel));
        } else if (frame.channels == 1) {
            for (size_t channel = 0; channel < channels; ++channel)
                input[channel] = frame.channel(0);
        } else {
            mixed.resize(frame.samples);
            for (uint32_t index = 0; index < frame.samples; ++index)
                mixed[index] = (frame.channel(0)[index] + frame.channel(1)[index]) / 2;
            input[0] = mixed.data();
        }
        if (resampling)
            return resampler.convert(input.data(), frame.samples, audio.channels, stop);
        if (!fits(audio.channels, frame.samples)) {
            stop = kOverBudget;
            return false;
        }
        for (size_t channel = 0; channel < channels; ++channel)
            audio.channels[channel].insert(audio.channels[channel].end(), input[channel], input[channel] + frame.samples);
        return true;
    };

    FfmpegDemuxer demuxer([&](Sample&& sample) {
        if (!track || sample.trackId != track->id || !stop.empty())
            return;
        frames.clear();
        // A packet that doesn't decode is left out, the way a player goes past it.
        if (!decoder.decode(sample.data.data(), sample.data.size(), sample.presentationTime, frames, sample.skipStart, sample.skipEnd)) {
            ++badPackets;
            packetError = decoder.error();
        }
        for (auto& frame : frames) {
            if (!append(frame))
                return;
        }
    }, readAt, static_cast<int64_t>(size), nullptr);

    if (!demuxer.open())
        return failWith(error, demuxer.error());
    for (auto& candidate : demuxer.tracks()) {
        if (candidate.kind == TrackKind::Audio) {
            track = &candidate;
            break;
        }
    }
    if (!track)
        return failWith(error, "the file has no audio track");
    if (!decoder.open(track->audioCodec, track->audioConfig, track->sampleRate, track->channels))
        return failWith(error, decoder.error());
    while (stop.empty() && demuxer.next()) { }
    frames.clear();
    if (stop.empty() && decoder.flush(frames)) {
        for (auto& frame : frames) {
            if (!append(frame))
                break;
        }
    }
    if (stop.empty() && resampling)
        resampler.convert(nullptr, 0, audio.channels, stop);
    if (!stop.empty())
        return failWith(error, stop);
    // A file cut short still gives what came before the cut.
    if (!audio.frames()) {
        if (!demuxer.error().empty())
            return failWith(error, demuxer.error());
        if (badPackets)
            return failWith(error, std::to_string(badPackets) + " packets and none decoded: " + packetError);
        return failWith(error, "the file has no samples");
    }
    return true;
}

} // namespace

bool isWav(const uint8_t* data, size_t size)
{
    return size >= 12 && !std::memcmp(data, "RIFF", 4) && !std::memcmp(data + 8, "WAVE", 4);
}

bool readWav(const uint8_t* data, size_t size, DecodedAudio& audio, std::string& error)
{
    if (!isWav(data, size))
        return failWith(error, "not a RIFF WAVE file");
    const uint8_t* format = nullptr;
    uint32_t formatSize = 0;
    const uint8_t* samples = nullptr;
    size_t samplesSize = 0;
    size_t at = 12;
    while (size - at >= 8) {
        uint32_t chunkSize = le32(data + at + 4);
        const uint8_t* body = data + at + 8;
        size_t left = size - at - 8;
        if (!std::memcmp(data + at, "fmt ", 4)) {
            if (chunkSize > left)
                return failWith(error, "the WAV format chunk runs past the file");
            format = body;
            formatSize = chunkSize;
        } else if (!std::memcmp(data + at, "data", 4)) {
            // A file written as a stream can leave the size too big, so it stops at the end.
            samples = body;
            samplesSize = std::min<size_t>(chunkSize, left);
            break;
        }
        if (chunkSize > left)
            break;
        at += 8 + chunkSize + (chunkSize & 1);
        if (at > size)
            break;
    }
    if (!format || formatSize < 16)
        return failWith(error, "the WAV has no format chunk");
    if (!samples)
        return failWith(error, "the WAV has no data chunk");

    uint32_t tag = le16(format);
    uint32_t channels = le16(format + 2);
    uint32_t rate = le32(format + 4);
    uint32_t blockAlign = le16(format + 12);
    uint32_t bits = le16(format + 14);
    // WAVE_FORMAT_EXTENSIBLE names the real format in its subformat GUID's first two bytes.
    if (tag == 0xfffe) {
        if (formatSize < 40)
            return failWith(error, "the WAV's extensible format chunk is cut short");
        tag = le16(format + 24);
    }
    bool isFloat = tag == 3;
    if (tag != 1 && !isFloat)
        return failWith(error, "the WAV isn't PCM or float, format " + std::to_string(tag));
    bool bitsFit = isFloat ? bits == 32 || bits == 64 : bits == 8 || bits == 16 || bits == 24 || bits == 32;
    if (!bitsFit)
        return failWith(error, "the WAV has " + std::to_string(bits) + "-bit samples");
    if (!channels || channels > kMaxWavChannels)
        return failWith(error, "the WAV has " + std::to_string(channels) + " channels");
    if (rate < kMinWavRate || rate > kMaxWavRate)
        return failWith(error, "the WAV's sample rate is " + std::to_string(rate) + " Hz");
    uint32_t bytes = bits / 8;
    if (blockAlign < channels * bytes)
        return failWith(error, "the WAV's block is smaller than its samples");

    size_t count = samplesSize / blockAlign;
    if (static_cast<uint64_t>(count) * channels > kMaxDecodedSamples)
        return failWith(error, kOverBudget);
    audio.sampleRate = rate;
    audio.channels.assign(channels, std::vector<float>(count));
    for (size_t frame = 0; frame < count; ++frame) {
        const uint8_t* block = samples + frame * blockAlign;
        for (uint32_t channel = 0; channel < channels; ++channel)
            audio.channels[channel][frame] = wavSample(block + channel * bytes, bits, isFloat);
    }
    return true;
}


bool resampleAudio(DecodedAudio& audio, uint32_t sampleRate, std::string& error)
{
    if (!sampleRate)
        return failWith(error, "no sample rate to change to");
    if (audio.sampleRate == sampleRate || audio.channels.empty()) {
        audio.sampleRate = sampleRate;
        return true;
    }
    Resampler resampler;
    size_t channels = audio.channels.size();
    if (!resampler.open(static_cast<uint32_t>(channels), audio.sampleRate, sampleRate, error))
        return false;
    DecodedAudio out;
    out.sampleRate = sampleRate;
    out.channels.resize(channels);
    size_t total = audio.frames();
    uint64_t expected = static_cast<uint64_t>(total) * sampleRate / audio.sampleRate + 64;
    if (!fits(out.channels, expected) || (total + expected) * channels > kMaxDecodedSamples)
        return failWith(error, kOverBudget);
    for (auto& channel : out.channels)
        channel.reserve(static_cast<size_t>(expected));
    // In pieces, so the resampler's own buffers stay small.
    constexpr size_t kPiece = 16384;
    std::vector<const float*> input(channels);
    for (size_t at = 0; at < total; at += kPiece) {
        for (size_t channel = 0; channel < channels; ++channel)
            input[channel] = audio.channels[channel].data() + at;
        if (!resampler.convert(input.data(), static_cast<uint32_t>(std::min(kPiece, total - at)), out.channels, error))
            return false;
    }
    if (!resampler.convert(nullptr, 0, out.channels, error))
        return false;
    audio = std::move(out);
    return true;
}

bool decodeAudioFile(const uint8_t* data, size_t size, uint32_t sampleRate, bool mixToMono, DecodedAudio& audio, std::string& error)
{
    audio = DecodedAudio();
    if (isWav(data, size)) {
        if (!readWav(data, size, audio, error))
            return false;
        if (sampleRate && !resampleAudio(audio, sampleRate, error))
            return false;
    } else if (!decodeCompressed(data, size, sampleRate, audio, error))
        return false;
    if (mixToMono && audio.channels.size() > 1) {
        auto& mono = audio.channels[0];
        float scale = 1.0f / audio.channels.size();
        for (size_t index = 0; index < mono.size(); ++index) {
            float sum = 0;
            for (auto& channel : audio.channels)
                sum += channel[index];
            mono[index] = sum * scale;
        }
        audio.channels.resize(1);
    }
    return true;
}

} // namespace Media
