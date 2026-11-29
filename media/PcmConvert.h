#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace Media {

// A float sample, full scale at 1, as 16-bit: scaled by 32768, rounded half away from zero and
// clamped, so full scale is 32767 and nothing steps above it. NaN is silence.
inline int16_t floatToPcm16(float sample)
{
    if (!(sample == sample))
        return 0;
    float scaled = sample * 32768.0f;
    if (scaled >= 32767.0f)
        return 32767;
    if (scaled <= -32768.0f)
        return -32768;
    return static_cast<int16_t>(scaled >= 0 ? scaled + 0.5f : scaled - 0.5f);
}

// Planar floats, plane(channel) giving a channel's samples, appended to pcm as interleaved 16-bit.
template<typename Plane>
void appendInterleavedPcm16(std::vector<int16_t>& pcm, size_t samples, size_t channels, Plane plane)
{
    size_t start = pcm.size();
    pcm.resize(start + samples * channels);
    int16_t* out = pcm.data() + start;
    for (size_t channel = 0; channel < channels; ++channel) {
        const float* in = plane(channel);
        for (size_t sample = 0; sample < samples; ++sample)
            out[sample * channels + channel] = floatToPcm16(in[sample]);
    }
}

} // namespace Media
