// The level stage for a stream folded to stereo on its way to a stereo or mono TV, or to the GamePad
// beside a surround TV's own channels: a makeup gain that undoes what the fold's full-scale scaling
// takes off, a gain from AC-3's dialnorm to a dialog target, a peak limiter so the louder mix can't
// clip, and the GamePad's trim against the TV. Stereo and mono streams never come through here. Pure
// logic, so the Mac checks run it as it is.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace Media::Audio {

// The AC-3 decoder's dynamic range control: off, the stream's dynrng words (FFmpeg's own default),
// or its compr words where it has them, the heavier profile.
enum class Drc : uint8_t {
    Off,
    Light,
    Heavy,
};

const char* drcName(Drc);

struct LoudnessSettings {
    // Whether the stage runs at all. Off folds the way the rows always did.
    bool on { true };
    Drc drc { Drc::Light };
    // The dialog level dialnorm is taken to, in dBFS. 0 leaves dialnorm out.
    float dialogTarget { -24 };
    // How much louder the GamePad plays a folded stream than the TV, in dB. The louder of the two
    // sits at the makeup level and the other one under it, so neither bus goes past the limiter's
    // ceiling.
    float gamepadTrimDb { 3 };

    // AUDIO_FOLD_GAIN, AUDIO_DRC, AUDIO_DIALNORM_TARGET and AUDIO_GAMEPAD_TRIM_DB from the
    // environment, which an app's own env.txt sets.
    static LoudnessSettings fromEnvironment();
};

// The fold's gains, each channel's into left and right, as Layout::stereo() gives them. The makeup
// is what brings the louder side's sum of squared gains back to 1, so channels of equal level that
// don't move together fold to that same level on each side.
float makeupFor(const std::vector<std::array<float, 2>>& gains);

// AC-3 or E-AC-3 dialnorm from the first sync frame in data, -1 to -31, or 0 when there's no frame
// to read it from.
int dialnormOf(const uint8_t* data, size_t size);

// The gain in dB from dialnorm to target, held to -12 to +6. -31, which encoders write when they
// don't measure, and 0 give no gain.
float dialnormGainDb(int dialnorm, float target);

float fromDb(float db);

// A per-stream peak limiter on a stereo pair: the gain drops at once to keep a peak at the ceiling
// and comes back over the release.
class Limiter {
public:
    static constexpr float kCeiling = 0.891f; // -1 dBFS
    static constexpr float kReleaseMs = 100;

    void process(float* left, float* right, size_t samples, uint32_t sampleRate);
    void reset() { m_gain = 1; }
    // Samples the limiter turned down, since the last reset of the count.
    uint64_t limited() const { return m_limited; }
    float lowestGain() const { return m_lowest; }

private:
    float m_gain { 1 };
    float m_lowest { 1 };
    uint64_t m_limited { 0 };
};

// The TV's and the GamePad's gains for a folded stream: the louder one at 1, the other at the trim
// under it.
struct Bus {
    float tv { 1 };
    float gamepad { 1 };
    bool operator==(const Bus& other) const { return tv == other.tv && gamepad == other.gamepad; }
};

Bus busFor(float gamepadTrimDb);

} // namespace Media::Audio
