// The layout in Layout.h.

#include "Layout.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace Media::Audio {

const char* channelName(Channel channel)
{
    switch (channel) {
    case Channel::FrontLeft:
        return "FL";
    case Channel::FrontRight:
        return "FR";
    case Channel::FrontCenter:
        return "FC";
    case Channel::LowFrequency:
        return "LFE";
    case Channel::BackLeft:
        return "BL";
    case Channel::BackRight:
        return "BR";
    case Channel::BackCenter:
        return "BC";
    case Channel::SideLeft:
        return "SL";
    case Channel::SideRight:
        return "SR";
    case Channel::GamePadLeft:
        return "GL";
    case Channel::GamePadRight:
        return "GR";
    default:
        return "?";
    }
}

const char* tvModeName(uint32_t mode)
{
    if (mode == TvMono)
        return "mono";
    if (mode == TvSurround)
        return "surround";
    return "stereo";
}

Layout::Layout(std::vector<Channel> channels, Levels levels)
    : m_channels(std::move(channels))
    , m_levels(levels)
{
}

Layout Layout::standard(unsigned count)
{
    if (count == 1)
        return Layout({ Channel::FrontCenter });
    if (count == 2)
        return Layout({ Channel::FrontLeft, Channel::FrontRight });
    return Layout();
}

bool Layout::gamePadFold() const
{
    size_t count = m_channels.size();
    return count > 2 && m_channels[count - 2] == Channel::GamePadLeft && m_channels[count - 1] == Channel::GamePadRight;
}

Layout Layout::withGamePadFold() const
{
    Layout layout = *this;
    layout.m_channels.push_back(Channel::GamePadLeft);
    layout.m_channels.push_back(Channel::GamePadRight);
    return layout;
}

bool Layout::supported() const
{
    size_t stream = streamCount();
    if (!stream || stream > kMaxChannels)
        return false;
    for (size_t index = 0; index < m_channels.size(); ++index) {
        if (channelName(m_channels[index])[0] == '?')
            return false;
        if (index < stream && (m_channels[index] == Channel::GamePadLeft || m_channels[index] == Channel::GamePadRight))
            return false;
        if (std::count(m_channels.begin(), m_channels.end(), m_channels[index]) > 1)
            return false;
    }
    return true;
}

std::string Layout::names() const
{
    std::string text;
    for (auto channel : m_channels) {
        if (!text.empty())
            text += ' ';
        text += channelName(channel);
    }
    return text;
}

bool Layout::operator==(const Layout& other) const
{
    return m_channels == other.m_channels && m_levels.center == other.m_levels.center
        && m_levels.surround == other.m_levels.surround && m_levels.lfe == other.m_levels.lfe && m_bus == other.m_bus;
}

std::vector<std::array<float, 2>> Layout::stereo(bool lfe) const
{
    std::vector<std::array<float, 2>> gains(m_channels.size());
    for (size_t index = 0; index < m_channels.size(); ++index) {
        float c = m_levels.center, s = m_levels.surround;
        switch (m_channels[index]) {
        case Channel::FrontLeft:
            gains[index] = { 1, 0 };
            break;
        case Channel::FrontRight:
            gains[index] = { 0, 1 };
            break;
        case Channel::FrontCenter:
            gains[index] = { c, c };
            break;
        case Channel::LowFrequency:
            gains[index] = { lfe ? m_levels.lfe : 0, lfe ? m_levels.lfe : 0 };
            break;
        case Channel::BackCenter:
            // One surround split over both sides.
            gains[index] = { s * kMinus3dB, s * kMinus3dB };
            break;
        case Channel::SideLeft:
        case Channel::BackLeft:
            gains[index] = { s, 0 };
            break;
        case Channel::SideRight:
        case Channel::BackRight:
            gains[index] = { 0, s };
            break;
        default:
            gains[index] = { 0, 0 };
            break;
        }
    }
    // Scaled by the larger side's sum, so the mix stays within full scale the way AC-3's own
    // downmix and swresample keep it.
    float most = 0;
    for (unsigned side = 0; side < 2; ++side) {
        float sum = 0;
        for (auto& gain : gains)
            sum += std::fabs(gain[side]);
        most = std::max(most, sum);
    }
    if (most > 1) {
        for (auto& gain : gains) {
            gain[0] /= most;
            gain[1] /= most;
        }
    }
    return gains;
}

std::vector<Row> Layout::rows(uint32_t tvMode, bool lfe, bool discrete) const
{
    auto gains = stereo(lfe);
    std::vector<Row> rows(gains.size());
    bool spread = discreteFor(tvMode, discrete);
    bool ownFold = gamePadFold();
    for (size_t index = 0; index < gains.size(); ++index) {
        float left = gains[index][0], right = gains[index][1];
        if (tvMode == TvMono)
            left = right = (left + right) / 2;
        if (ownFold) {
            float toLeft = m_channels[index] == Channel::GamePadLeft ? 1 : 0;
            float toRight = m_channels[index] == Channel::GamePadRight ? 1 : 0;
            if (tvMode == TvMono)
                toLeft = toRight = (toLeft + toRight) / 2;
            rows[index].drc[0] = toLeft * m_bus.gamepad;
            rows[index].drc[1] = toRight * m_bus.gamepad;
            if (index >= streamCount())
                continue;
        } else {
            rows[index].drc[0] = left * m_bus.gamepad;
            rows[index].drc[1] = right * m_bus.gamepad;
        }
        auto& tv = rows[index].tv;
        if (!spread) {
            tv[TvLeft] = left * m_bus.tv;
            tv[TvRight] = right * m_bus.tv;
            continue;
        }
        switch (m_channels[index]) {
        case Channel::FrontLeft:
            tv[TvLeft] = 1;
            break;
        case Channel::FrontRight:
            tv[TvRight] = 1;
            break;
        case Channel::FrontCenter:
            tv[TvCenter] = 1;
            break;
        case Channel::LowFrequency:
            tv[TvSub] = 1;
            break;
        case Channel::BackCenter:
            tv[TvSurroundLeft] = tv[TvSurroundRight] = kMinus3dB;
            break;
        case Channel::SideLeft:
        case Channel::BackLeft:
            tv[TvSurroundLeft] = 1;
            break;
        case Channel::SideRight:
        case Channel::BackRight:
            tv[TvSurroundRight] = 1;
            break;
        default:
            break;
        }
        for (auto& gain : tv)
            gain *= m_bus.tv;
    }
    return rows;
}

void Layout::fold(const float* const* planes, size_t samples, float* left, float* right, bool lfe) const
{
    auto gains = stereo(lfe);
    std::fill(left, left + samples, 0.0f);
    std::fill(right, right + samples, 0.0f);
    for (size_t index = 0; index < gains.size(); ++index) {
        const float* in = planes[index];
        float toLeft = gains[index][0], toRight = gains[index][1];
        if (toLeft) {
            for (size_t sample = 0; sample < samples; ++sample)
                left[sample] += in[sample] * toLeft;
        }
        if (toRight) {
            for (size_t sample = 0; sample < samples; ++sample)
                right[sample] += in[sample] * toRight;
        }
    }
}

void Layout::fold(const int16_t* samples, size_t frames, int16_t* out, bool lfe) const
{
    auto gains = stereo(lfe);
    size_t channels = m_channels.size();
    for (size_t frame = 0; frame < frames; ++frame) {
        float left = 0, right = 0;
        for (size_t index = 0; index < channels; ++index) {
            float sample = samples[frame * channels + index];
            left += sample * gains[index][0];
            right += sample * gains[index][1];
        }
        out[frame * 2] = static_cast<int16_t>(std::lrint(std::clamp(left, -32768.0f, 32767.0f)));
        out[frame * 2 + 1] = static_cast<int16_t>(std::lrint(std::clamp(right, -32768.0f, 32767.0f)));
    }
}

bool lfeMixFromEnvironment()
{
    const char* value = getenv("AUDIO_LFE_MIX");
    return value && atoi(value) > 0;
}

bool tvSurroundFromEnvironment()
{
    const char* value = getenv("AUDIO_TV_SURROUND");
    return !value || !*value || atoi(value) != 0;
}

TvOrder tvOrderFor(const char* value)
{
    TvOrder order;
    if (!value || !*value)
        return order;
    TvOrder wanted;
    unsigned seen = 0;
    size_t length = strlen(value);
    for (size_t slot = 0; slot < length && slot < 6; ++slot) {
        unsigned channel = static_cast<unsigned>(value[slot] - '0');
        if (channel > 5 || (seen & (1u << channel)))
            break;
        seen |= 1u << channel;
        wanted.channel[slot] = static_cast<uint8_t>(channel);
    }
    if (length != 6 || seen != 0x3f) {
        order.note = "isn't six digits 0 to 5 each once, so the order is 012345";
        return order;
    }
    return wanted;
}

std::string tvOrderName(const TvOrder& order)
{
    std::string text;
    for (auto channel : order.channel)
        text += static_cast<char>('0' + channel);
    return text;
}

} // namespace Media::Audio
