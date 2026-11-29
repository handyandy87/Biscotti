// A WAV file of 16-bit PCM stereo, or mono through parsePcmWav(), read from its bytes in memory: the
// rate, the length and where the samples are, then the samples split into one buffer a channel for
// two AX voices, or copied out interleaved. Nothing else is taken, so a sound meant for a voice comes
// out as the file has it or not at all.
//
// Internal.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace Media::Audio {

struct Wav {
    uint32_t rate { 0 };
    uint32_t frames { 0 };
    uint16_t channels { 2 };
    // The interleaved little-endian samples, left then right, inside the bytes parseWav() read.
    const uint8_t* samples { nullptr };

    double seconds() const { return rate ? static_cast<double>(frames) / rate : 0; }
};

// Finds the fmt and data chunks in size bytes at data, skipping any other chunk. False with error
// set for anything but a RIFF WAVE of 16-bit PCM in two channels with at least one frame, or with a
// chunk that runs past the end.
bool parseWav(const uint8_t* data, size_t size, Wav&, std::string& error);

// The same, taking one channel as well as two.
bool parsePcmWav(const uint8_t* data, size_t size, Wav&, std::string& error);

// Copies wav's samples into out, frames times channels of them interleaved, in the host's byte order.
void readWav(const Wav&, int16_t* out);

// Copies a stereo wav's samples into left and right, frames each, in the host's byte order.
void splitWav(const Wav&, int16_t* left, int16_t* right);

} // namespace Media::Audio
