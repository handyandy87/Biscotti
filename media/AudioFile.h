// A whole audio file in memory decoded to float at the rate asked for, for Web Audio's
// decodeAudioData and the HRTF data. WAV with PCM samples is read here; MP4 and M4A, MP3 and ADTS
// AAC go through FfmpegDemuxer and AudioDecoder, and the rate change through swresample. Only the
// first audio track comes out, and more than two channels come out as stereo except from WAV.
// Every call can come from any thread, one call per file.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace Media {

struct DecodedAudio {
    uint32_t sampleRate { 0 };
    // A vector of samples for each channel, all the same length.
    std::vector<std::vector<float>> channels;

    size_t frames() const { return channels.empty() ? 0 : channels[0].size(); }
};

// Whether the bytes start like a RIFF WAVE file.
bool isWav(const uint8_t* data, size_t size);

// A RIFF WAVE file of 8, 16, 24 or 32-bit integer or 32 or 64-bit float samples, at its own rate,
// up to 32 channels. WAVE_FORMAT_EXTENSIBLE counts when its subformat is one of those.
bool readWav(const uint8_t* data, size_t size, DecodedAudio&, std::string& error);

// Any file the above takes. sampleRate 0 keeps the file's own. mixToMono averages the channels
// into one.
bool decodeAudioFile(const uint8_t* data, size_t size, uint32_t sampleRate, bool mixToMono, DecodedAudio&, std::string& error);

// Changes audio's rate, keeping its channels.
bool resampleAudio(DecodedAudio&, uint32_t sampleRate, std::string& error);

} // namespace Media
