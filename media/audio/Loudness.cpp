// The level stage in Loudness.h.

#include "Loudness.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <strings.h>

namespace Media::Audio {

const char* drcName(Drc drc)
{
    if (drc == Drc::Off)
        return "off";
    if (drc == Drc::Heavy)
        return "heavy";
    return "light";
}

namespace {

bool number(const char* name, float& out)
{
    const char* value = getenv(name);
    if (!value || !*value)
        return false;
    char* end = nullptr;
    float parsed = strtof(value, &end);
    if (end == value)
        return false;
    out = parsed;
    return true;
}

} // namespace

LoudnessSettings LoudnessSettings::fromEnvironment()
{
    LoudnessSettings settings;
    if (const char* value = getenv("AUDIO_FOLD_GAIN"))
        settings.on = atoi(value) != 0;
    if (const char* value = getenv("AUDIO_DRC")) {
        if (!strcasecmp(value, "off") || !strcmp(value, "0"))
            settings.drc = Drc::Off;
        else if (!strcasecmp(value, "heavy"))
            settings.drc = Drc::Heavy;
        else
            settings.drc = Drc::Light;
    }
    if (const char* value = getenv("AUDIO_DIALNORM_TARGET"); value && !strcasecmp(value, "off"))
        settings.dialogTarget = 0;
    else
        number("AUDIO_DIALNORM_TARGET", settings.dialogTarget);
    settings.dialogTarget = std::clamp(settings.dialogTarget, -31.0f, 0.0f);
    number("AUDIO_GAMEPAD_TRIM_DB", settings.gamepadTrimDb);
    settings.gamepadTrimDb = std::clamp(settings.gamepadTrimDb, -12.0f, 12.0f);
    return settings;
}

float makeupFor(const std::vector<std::array<float, 2>>& gains)
{
    float most = 0;
    for (unsigned side = 0; side < 2; ++side) {
        float sum = 0;
        for (auto& gain : gains)
            sum += gain[side] * gain[side];
        most = std::max(most, sum);
    }
    if (most <= 0)
        return 1;
    // Never below 1: a fold that adds up to more than one channel's power isn't turned down.
    return std::max(1.0f, 1 / std::sqrt(most));
}

int dialnormOf(const uint8_t* data, size_t size)
{
    // Ten bytes hold everything up to dialnorm in either.
    for (size_t at = 0; at + 10 <= size; ++at) {
        if (data[at] != 0x0b || data[at + 1] != 0x77)
            continue;
        const uint8_t* frame = data + at;
        // Bits from the start of the frame, high bit first.
        auto bits = [frame](unsigned from, unsigned count) {
            unsigned value = 0;
            for (unsigned bit = from; bit < from + count; ++bit)
                value = value << 1 | ((frame[bit / 8] >> (7 - bit % 8)) & 1);
            return value;
        };
        // bsid sits at bit 40 in both.
        unsigned bsid = bits(40, 5);
        unsigned dialnorm = 0;
        if (bsid <= 10) {
            unsigned acmod = bits(48, 3);
            unsigned next = 51;
            if ((acmod & 1) && acmod != 1)
                next += 2;
            if (acmod & 4)
                next += 2;
            if (acmod == 2)
                next += 2;
            // lfeon, then dialnorm.
            dialnorm = bits(next + 1, 5);
        } else if (bsid <= 16) {
            dialnorm = bits(45, 5);
        } else {
            continue;
        }
        return dialnorm ? -static_cast<int>(dialnorm) : -31;
    }
    return 0;
}

float dialnormGainDb(int dialnorm, float target)
{
    if (!target || !dialnorm || dialnorm <= -31)
        return 0;
    return std::clamp(target - static_cast<float>(dialnorm), -12.0f, 6.0f);
}

float fromDb(float db)
{
    return std::pow(10.0f, db / 20);
}

void Limiter::process(float* left, float* right, size_t samples, uint32_t sampleRate)
{
    float release = 1 - std::exp(-1000 / (kReleaseMs * static_cast<float>(sampleRate ? sampleRate : 48000)));
    for (size_t sample = 0; sample < samples; ++sample) {
        float peak = std::max(std::fabs(left[sample]), std::fabs(right[sample]));
        float wanted = peak > kCeiling ? kCeiling / peak : 1;
        if (wanted < m_gain)
            m_gain = wanted;
        else
            m_gain += (wanted - m_gain) * release;
        if (m_gain > 0.9999f)
            m_gain = 1;
        if (m_gain < 1) {
            left[sample] *= m_gain;
            right[sample] *= m_gain;
            ++m_limited;
            m_lowest = std::min(m_lowest, m_gain);
        }
    }
}

Bus busFor(float gamepadTrimDb)
{
    Bus bus;
    if (gamepadTrimDb >= 0)
        bus.tv = fromDb(-gamepadTrimDb);
    else
        bus.gamepad = fromDb(gamepadTrimDb);
    return bus;
}

} // namespace Media::Audio
