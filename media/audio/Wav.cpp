// The reader in Wav.h.

#include "Wav.h"

#include <cstdio>
#include <cstring>

namespace Media::Audio {

namespace {

constexpr uint16_t kFormatPcm = 1;

uint16_t little16(const uint8_t* at)
{
    return static_cast<uint16_t>(at[0] | at[1] << 8);
}

uint32_t little32(const uint8_t* at)
{
    return static_cast<uint32_t>(at[0]) | static_cast<uint32_t>(at[1]) << 8 | static_cast<uint32_t>(at[2]) << 16
        | static_cast<uint32_t>(at[3]) << 24;
}

bool fail(std::string& error, const char* fmt, unsigned value = 0)
{
    char text[96];
    snprintf(text, sizeof(text), fmt, value);
    error = text;
    return false;
}

// parseWav() and parsePcmWav(), the second with mono allowed.
bool parse(const uint8_t* data, size_t size, Wav& wav, std::string& error, bool mono)
{
    wav = Wav { };
    if (size < 12 || memcmp(data, "RIFF", 4) || memcmp(data + 8, "WAVE", 4))
        return fail(error, "not a RIFF WAVE file");
    bool haveFormat = false;
    const uint8_t* samples = nullptr;
    uint32_t sampleBytes = 0;
    // Chunks follow the header, each an id, a size and the body, padded to an even length.
    size_t at = 12;
    while (at + 8 <= size) {
        const uint8_t* chunk = data + at;
        uint32_t length = little32(chunk + 4);
        if (length > size - at - 8)
            return fail(error, "a chunk runs %u bytes past the end", static_cast<unsigned>(length - (size - at - 8)));
        const uint8_t* body = chunk + 8;
        if (!memcmp(chunk, "fmt ", 4)) {
            if (length < 16)
                return fail(error, "a fmt chunk of %u bytes", length);
            uint16_t format = little16(body);
            uint16_t channels = little16(body + 2);
            uint32_t rate = little32(body + 4);
            uint16_t blockAlign = little16(body + 12);
            uint16_t bits = little16(body + 14);
            if (format != kFormatPcm)
                return fail(error, "format 0x%04x, not PCM", format);
            if (bits != 16)
                return fail(error, "%u-bit samples, not 16", bits);
            if (channels != 2 && !(mono && channels == 1))
                return fail(error, mono ? "%u channels, not 1 or 2" : "%u channels, not 2", channels);
            if (blockAlign != channels * 2)
                return fail(error, "%u bytes a frame, not 2 a channel", blockAlign);
            if (!rate)
                return fail(error, "a rate of 0");
            wav.rate = rate;
            wav.channels = channels;
            haveFormat = true;
        } else if (!memcmp(chunk, "data", 4)) {
            samples = body;
            sampleBytes = length;
        }
        at += 8 + static_cast<size_t>(length) + (length & 1);
    }
    if (!haveFormat)
        return fail(error, "no fmt chunk");
    if (!samples)
        return fail(error, "no data chunk");
    if (sampleBytes < 2u * wav.channels)
        return fail(error, "no samples");
    wav.frames = sampleBytes / (2u * wav.channels);
    wav.samples = samples;
    return true;
}

} // namespace

bool parseWav(const uint8_t* data, size_t size, Wav& wav, std::string& error)
{
    return parse(data, size, wav, error, false);
}

bool parsePcmWav(const uint8_t* data, size_t size, Wav& wav, std::string& error)
{
    return parse(data, size, wav, error, true);
}

void readWav(const Wav& wav, int16_t* out)
{
    const uint8_t* at = wav.samples;
    for (uint32_t sample = 0; sample < wav.frames * wav.channels; ++sample, at += 2)
        out[sample] = static_cast<int16_t>(little16(at));
}

void splitWav(const Wav& wav, int16_t* left, int16_t* right)
{
    const uint8_t* at = wav.samples;
    for (uint32_t frame = 0; frame < wav.frames; ++frame, at += 4) {
        left[frame] = static_cast<int16_t>(little16(at));
        right[frame] = static_cast<int16_t>(little16(at + 2));
    }
}

} // namespace Media::Audio
