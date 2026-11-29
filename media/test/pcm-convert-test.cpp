// floatToPcm16 and appendInterleavedPcm16 in PcmConvert.h: full scale, rounding, NaN, and a sweep
// against the 32767 scaling the VOD player used to have, which has to stay within one step.
#include "PcmConvert.h"

#include <cmath>
#include <cstdio>
#include <limits>
#include <string>

namespace {

int failures = 0;

void check(bool ok, const std::string& what)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok)
        failures++;
}

int16_t old32767(float sample)
{
    float value = std::clamp(sample, -1.0f, 1.0f);
    return static_cast<int16_t>(std::lrint(value * 32767.0f));
}

} // namespace

int main()
{
    using Media::floatToPcm16;
    check(floatToPcm16(0) == 0, "silence is 0");
    check(floatToPcm16(1.0f) == 32767, "full scale is 32767");
    check(floatToPcm16(-1.0f) == -32768, "negative full scale is -32768");
    check(floatToPcm16(1.5f) == 32767 && floatToPcm16(-1.5f) == -32768, "past full scale clamps");
    check(floatToPcm16(std::numeric_limits<float>::infinity()) == 32767, "infinity clamps");
    check(floatToPcm16(std::nanf("")) == 0, "NaN is silence");
    check(floatToPcm16(0.5f / 32768.0f) == 1 && floatToPcm16(-0.5f / 32768.0f) == -1, "half a step rounds away from zero");
    check(floatToPcm16(0.4f / 32768.0f) == 0, "under half a step rounds to 0");
    check(floatToPcm16(0.5f) == 16384, "half scale is 16384");

    int worst = 0;
    bool monotonic = true;
    int16_t last = -32768;
    for (int i = -40000; i <= 40000; ++i) {
        float sample = static_cast<float>(i) / 32768.0f * 0.9999f;
        int16_t now = floatToPcm16(sample);
        worst = std::max(worst, std::abs(now - old32767(sample)));
        monotonic = monotonic && now >= last;
        last = now;
    }
    check(worst <= 1, "within one step of the 32767 scaling, worst " + std::to_string(worst));
    check(monotonic, "never steps down as the input rises");

    std::vector<int16_t> pcm { 7 };
    float left[3] = { 0.5f, -0.5f, 1.0f };
    float right[3] = { 0, 0.25f, -1.0f };
    Media::appendInterleavedPcm16(pcm, 3, 2, [&](size_t channel) { return channel ? right : left; });
    check(pcm.size() == 7 && pcm[0] == 7, "appends after what's there");
    check(pcm[1] == 16384 && pcm[2] == 0 && pcm[3] == -16384 && pcm[4] == 8192 && pcm[5] == 32767 && pcm[6] == -32768,
        "interleaves left then right per sample");

    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
