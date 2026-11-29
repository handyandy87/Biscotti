// A decoded stream's channels, in plane order, and the mix rows AX plays them with: for each
// channel, its gain into each TV channel and each GamePad channel. The rows fold anything up to 5.1
// to stereo with the stream's center and surround levels where the decoder gives them and -3 dB
// where it doesn't, leave the LFE out unless asked, and get scaled down together when a side would
// add up past full scale. With the TV set to Mono both sides get the same mix. With the TV set to
// surround and the discrete rows asked for, a stream with more than stereo puts each channel on its
// own TV channel instead, and the GamePad keeps the fold, or plays the two planes of its own fold
// a layout carries after the stream's channels. Otherwise the GamePad follows the TV, apart
// from a stereo layout that carries a folded stream's bus gains. Pure logic, so the Mac checks run
// it as it is.

#pragma once

#include "Loudness.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace Media::Audio {

// FFmpeg's AVChannel numbers, for the channels a stream up to 5.1 uses.
enum class Channel : uint8_t {
    FrontLeft = 0,
    FrontRight = 1,
    FrontCenter = 2,
    LowFrequency = 3,
    BackLeft = 4,
    BackRight = 5,
    BackCenter = 8,
    SideLeft = 9,
    SideRight = 10,
    // The GamePad's own fold of the stream's channels, with the level stage, after them. Only the
    // GamePad plays these, and with them it plays nothing else.
    GamePadLeft = 0xf0,
    GamePadRight = 0xf1,
    Unknown = 0xff,
};

const char* channelName(Channel);

// AVMGetTVAudioMode's values. 2 plays as stereo.
enum TvMode : uint32_t {
    TvMono = 0,
    TvStereo = 1,
    TvSurround = 3,
};

const char* tvModeName(uint32_t);

// Gain 0.7071, -3 dB.
constexpr float kMinus3dB = 0.70710678f;

struct Levels {
    // The center's and each surround's gain into its side of the stereo fold, and the LFE's when it
    // goes in at all.
    float center { kMinus3dB };
    float surround { kMinus3dB };
    float lfe { kMinus3dB };
    // Whether the levels came from the stream.
    bool fromStream { false };
};

// The TV's slots in a row.
enum TvSlot : uint8_t {
    TvLeft = 0,
    TvRight = 1,
    TvSurroundLeft = 2,
    TvSurroundRight = 3,
    TvCenter = 4,
    TvSub = 5,
};

// One channel's gains. The TV takes L, R, Ls, Rs, C and Sub, the GamePad L and R.
struct Row {
    std::array<float, 6> tv { };
    std::array<float, 2> drc { };
};

class Layout {
public:
    // A stream's channels, and the voices a layout can take with the GamePad's two.
    static constexpr size_t kMaxChannels = 6;
    static constexpr size_t kMaxVoices = kMaxChannels + 2;

    Layout() = default;
    explicit Layout(std::vector<Channel>, Levels = { });
    // What a stream with count channels and no names is taken to be: FC, then FL FR.
    static Layout standard(unsigned count);

    // Whether the rows can play it: 1 to 6 known channels of the stream, none twice, and the
    // GamePad's two after them or not at all.
    bool supported() const;
    // Whether it ends with the GamePad's own fold, and the same with it added.
    bool gamePadFold() const;
    Layout withGamePadFold() const;
    size_t count() const { return m_channels.size(); }
    Channel channel(size_t index) const { return m_channels[index]; }
    const Levels& levels() const { return m_levels; }
    // The TV's and the GamePad's gains on every row, 1 and 1 unless a fold set them.
    const Bus& bus() const { return m_bus; }
    Layout withBus(Bus bus) const
    {
        Layout layout = *this;
        layout.m_bus = bus;
        return layout;
    }
    // "FL FR FC LFE SL SR".
    std::string names() const;

    bool operator==(const Layout&) const;
    bool operator!=(const Layout& other) const { return !(*this == other); }

    // The stereo fold, each channel's gain into the left and the right, scaled so neither side adds
    // up past 1. lfe puts the LFE in at its level.
    std::vector<std::array<float, 2>> stereo(bool lfe) const;
    // Whether rows() puts each channel on its own TV channel: the TV in surround, discrete asked
    // for, and more than plain mono or stereo to play.
    bool discreteFor(uint32_t tvMode, bool discrete) const { return tvMode == TvSurround && discrete && !plain(); }
    // Each channel's row for the TV in tvMode, the GamePad the same, each times its bus gain. With
    // discreteFor(), the TV gets each channel on its own slot at 1, a back center split over both
    // surrounds at -3 dB and the LFE on Sub whatever lfe says, and the GamePad the stereo fold. With
    // gamePadFold(), the GamePad plays only its two planes, and the TV never plays them.
    std::vector<Row> rows(uint32_t tvMode, bool lfe, bool discrete = false) const;
    // Mixes planes, count() of them with samples each, into left and right with the stereo fold.
    void fold(const float* const* planes, size_t samples, float* left, float* right, bool lfe) const;
    // The same for frames of interleaved 16-bit samples, count() to a frame, into out as stereo
    // frames.
    void fold(const int16_t* samples, size_t frames, int16_t* out, bool lfe) const;
    // Whether the channels are what standard() gives for their count, which need no fold.
    bool plain() const { return m_channels == standard(static_cast<unsigned>(m_channels.size())).m_channels; }
    // The stream's own channels, without the GamePad's two.
    size_t streamCount() const { return gamePadFold() ? m_channels.size() - 2 : m_channels.size(); }

private:
    std::vector<Channel> m_channels;
    Levels m_levels;
    Bus m_bus;
};

// AUDIO_LFE_MIX=1 in the environment puts the LFE in the fold.
bool lfeMixFromEnvironment();

// AUDIO_TV_SURROUND=0 in the environment keeps the stereo fold on a TV set to surround. On when unset.
bool tvSurroundFromEnvironment();

// Which AX TV channel each slot goes out on, L R Ls Rs C Sub in that order.
struct TvOrder {
    std::array<uint8_t, 6> channel { 0, 1, 2, 3, 4, 5 };
    // Why the value given wasn't taken, or null.
    const char* note { nullptr };
};

// AUDIO_TV_ORDER's value: six digits, each AX channel once, "012345" being the default. Anything else
// gives the default and a note.
TvOrder tvOrderFor(const char*);
// "012345".
std::string tvOrderName(const TvOrder&);

} // namespace Media::Audio
