// Mac checks for Media::Audio::Layout, the mix rows AX gets for each channel:
//
//   layout-test [--swap-channels]
//
// Every AC-3 channel mode with and without the LFE, plus AAC's 5.1 with back surrounds: each channel
// on the side its name puts it, the center and a back center evenly on both, the LFE on neither
// unless asked, and no side adding up past 1 once folded. Then the numbers for 3/2 at the standard
// and the stream's levels, 1/0 at the same level as 1/0+LFE, the LFE switch, the TV's mono setting,
// the software fold matching the rows, the layouts the rows turn away, the TV's surround setting
// with discrete rows and AUDIO_TV_ORDER's parse, and Loudness.h's makeup,
// dialnorm, limiter, bus gains and switches. --swap-channels swaps
// the first two rows before the side check, which has to fail. Exits 1 on any failure.

#include "audio/Layout.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

using namespace Media::Audio;

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

bool near(float a, float b, float within = 0.0005f)
{
    return std::fabs(a - b) < within;
}

const Channel FL = Channel::FrontLeft, FR = Channel::FrontRight, FC = Channel::FrontCenter, LFE = Channel::LowFrequency;
const Channel BL = Channel::BackLeft, BR = Channel::BackRight, BC = Channel::BackCenter, SL = Channel::SideLeft, SR = Channel::SideRight;

struct Mode {
    const char* name;
    std::vector<Channel> channels;
};

// The layouts FFmpeg's AC-3 decoder gives for each acmod, in native order, and AAC's 5.1.
std::vector<Mode> modes()
{
    return {
        { "1+1", { FL, FR } },
        { "1/0", { FC } },
        { "1/0+LFE", { FC, LFE } },
        { "2/0", { FL, FR } },
        { "2/0+LFE", { FL, FR, LFE } },
        { "3/0", { FL, FR, FC } },
        { "3/0+LFE", { FL, FR, FC, LFE } },
        { "2/1", { FL, FR, BC } },
        { "2/1+LFE", { FL, FR, LFE, BC } },
        { "3/1", { FL, FR, FC, BC } },
        { "3/1+LFE", { FL, FR, FC, LFE, BC } },
        { "2/2", { FL, FR, SL, SR } },
        { "2/2+LFE", { FL, FR, LFE, SL, SR } },
        { "3/2", { FL, FR, FC, SL, SR } },
        { "3/2+LFE", { FL, FR, FC, LFE, SL, SR } },
        { "AAC 5.1", { FL, FR, FC, LFE, BL, BR } },
    };
}

// Each channel's row puts it where its name says, and neither side adds up past 1. Sums past 1
// before the fold come back to exactly 1.
bool sidesRight(const Layout& layout, std::vector<Row> rows, bool lfe, bool swapped)
{
    if (swapped && rows.size() > 1)
        std::swap(rows[0], rows[1]);
    bool ok = true;
    float sums[2] = { };
    for (size_t index = 0; index < rows.size(); ++index) {
        Channel channel = layout.channel(index);
        float left = rows[index].tv[0], right = rows[index].tv[1];
        bool both = channel == FC || channel == BC || (lfe && channel == LFE);
        bool toLeft = both || channel == FL || channel == SL || channel == BL;
        bool toRight = both || channel == FR || channel == SR || channel == BR;
        bool placed = (toLeft ? left > 0.1f : left == 0) && (toRight ? right > 0.1f : right == 0) && (!both || near(left, right));
        for (unsigned surround = 2; surround < 6; ++surround)
            placed = placed && rows[index].tv[surround] == 0;
        placed = placed && rows[index].drc[0] == left && rows[index].drc[1] == right;
        if (!placed) {
            printf("    %s: %s goes %.4f left, %.4f right\n", layout.names().c_str(), channelName(channel), left, right);
            ok = false;
        }
        sums[0] += left;
        sums[1] += right;
    }
    if (sums[0] > 1.0001f || sums[1] > 1.0001f) {
        printf("    %s: the sides add up to %.4f and %.4f\n", layout.names().c_str(), sums[0], sums[1]);
        ok = false;
    }
    return ok;
}

void everyMode(bool swapped)
{
    printf("every channel mode\n");
    for (const auto& mode : modes()) {
        Layout layout(mode.channels);
        char what[96];
        snprintf(what, sizeof(what), "%s: %s", mode.name, layout.names().c_str());
        check(layout.supported() && sidesRight(layout, layout.rows(TvStereo, false), false, swapped), what);
        if (std::count(mode.channels.begin(), mode.channels.end(), LFE)) {
            snprintf(what, sizeof(what), "%s with the LFE in", mode.name);
            check(sidesRight(layout, layout.rows(TvStereo, true), true, swapped), what);
        }
    }
}

void numbers()
{
    printf("numbers\n");
    Layout fiveOne({ FL, FR, FC, LFE, SL, SR });
    auto rows = fiveOne.rows(TvStereo, false);
    // L = FL + 0.707 FC + 0.707 SL, over 2.414.
    check(near(rows[0].tv[0], 0.4142f) && near(rows[2].tv[0], 0.2929f) && near(rows[4].tv[0], 0.2929f) && rows[3].tv[0] == 0,
        "3/2+LFE at -3 dB: FL 0.414, FC and SL 0.293, LFE 0");
    float leftSum = rows[0].tv[0] + rows[2].tv[0] + rows[4].tv[0];
    check(near(leftSum, 1), "the left adds up to 1");

    Levels stream;
    stream.center = 0.5946f;
    stream.surround = 0.5f;
    stream.fromStream = true;
    Layout streamLevels({ FL, FR, FC, LFE, SL, SR }, stream);
    rows = streamLevels.rows(TvStereo, false);
    float sum = 1 + 0.5946f + 0.5f;
    check(near(rows[0].tv[0], 1 / sum) && near(rows[2].tv[0], 0.5946f / sum) && near(rows[4].tv[0], 0.5f / sum),
        "the stream's -4.5 dB center and -6 dB surround");
    Levels off;
    off.surround = 0;
    rows = Layout({ FL, FR, FC, SL, SR }, off).rows(TvStereo, false);
    check(rows[3].tv[0] == 0 && rows[4].tv[1] == 0, "a stream that folds its surrounds out leaves them out");

    rows = Layout({ FL, FR, BC }).rows(TvStereo, false);
    check(near(rows[2].tv[0], 0.5f / 1.5f) && near(rows[2].tv[0], rows[2].tv[1]), "2/1: the back center at 0.707 of 0.707 on each side");

    auto mono = Layout({ FC }).rows(TvStereo, false);
    auto monoLfe = Layout({ FC, LFE }).rows(TvStereo, false);
    check(near(mono[0].tv[0], kMinus3dB) && near(mono[0].tv[1], kMinus3dB), "1/0 at 0.707 on both sides");
    check(near(monoLfe[0].tv[0], mono[0].tv[0]) && monoLfe[1].tv[0] == 0, "1/0+LFE the same, the LFE out");
    auto stereo = Layout::standard(2).rows(TvStereo, false);
    check(stereo[0].tv[0] == 1 && stereo[0].tv[1] == 0 && stereo[1].tv[1] == 1, "stereo as it is");
}

void lfe()
{
    printf("the LFE switch\n");
    Layout fiveOne({ FL, FR, FC, LFE, SL, SR });
    auto rows = fiveOne.rows(TvStereo, true);
    float sum = 1 + 3 * kMinus3dB;
    check(near(rows[3].tv[0], kMinus3dB / sum) && near(rows[3].tv[1], kMinus3dB / sum), "in at -3 dB, folded with the rest");
    check(near(rows[0].tv[0] + rows[2].tv[0] + rows[3].tv[0] + rows[4].tv[0], 1), "still adding up to 1");
    Levels stream;
    stream.lfe = 1;
    rows = Layout({ FL, FR, LFE }, stream).rows(TvStereo, true);
    check(near(rows[2].tv[0], 0.5f) && near(rows[0].tv[0], 0.5f), "at the stream's own level when it has one");
    rows = Layout({ FC, LFE }).rows(TvStereo, true);
    check(near(rows[0].tv[0], 0.5f) && near(rows[1].tv[0], 0.5f), "1/0+LFE: center and LFE share the side");
}

void monoTv()
{
    printf("the TV set to mono\n");
    bool same = true;
    for (const auto& mode : modes()) {
        Layout layout(mode.channels);
        auto rows = layout.rows(TvMono, false);
        auto stereo = layout.rows(TvStereo, false);
        for (size_t index = 0; index < rows.size(); ++index) {
            same = same && rows[index].tv[0] == rows[index].tv[1] && rows[index].drc[0] == rows[index].tv[0]
                && near(rows[index].tv[0], (stereo[index].tv[0] + stereo[index].tv[1]) / 2);
        }
    }
    check(same, "every channel the same on both sides, the average of its stereo row, the GamePad too");
    auto stereo = Layout::standard(2).rows(TvMono, false);
    check(near(stereo[0].tv[0], 0.5f) && near(stereo[1].tv[1], 0.5f), "stereo is (L + R) / 2");
    auto mono = Layout({ FC }).rows(TvMono, false);
    check(near(mono[0].tv[0], kMinus3dB), "1/0 stays at 0.707");
    auto surround = Layout({ FL, FR, FC, SL, SR }).rows(TvSurround, false);
    auto fold = Layout({ FL, FR, FC, SL, SR }).rows(TvStereo, false);
    bool asStereo = true;
    for (size_t index = 0; index < surround.size(); ++index)
        asStereo = asStereo && surround[index].tv == fold[index].tv && surround[index].drc == fold[index].drc;
    check(asStereo, "surround without discrete rows plays the stereo fold");
}

// The TV set to surround with discrete rows: each channel on its own slot at 1, the GamePad on the
// fold, and plain mono and stereo as they were.
void surroundTv()
{
    printf("the TV set to surround\n");
    bool ownSlot = true, padFolds = true;
    for (const auto& mode : modes()) {
        Layout layout(mode.channels);
        auto rows = layout.rows(TvSurround, false, true);
        auto fold = layout.rows(TvStereo, false);
        if (!layout.discreteFor(TvSurround, true))
            continue;
        for (size_t index = 0; index < rows.size(); ++index) {
            int wanted = -1;
            switch (layout.channel(index)) {
            case Channel::FrontLeft:
                wanted = TvLeft;
                break;
            case Channel::FrontRight:
                wanted = TvRight;
                break;
            case Channel::FrontCenter:
                wanted = TvCenter;
                break;
            case Channel::LowFrequency:
                wanted = TvSub;
                break;
            case Channel::SideLeft:
            case Channel::BackLeft:
                wanted = TvSurroundLeft;
                break;
            case Channel::SideRight:
            case Channel::BackRight:
                wanted = TvSurroundRight;
                break;
            default:
                break;
            }
            for (int slot = 0; slot < 6; ++slot) {
                float gain = rows[index].tv[slot];
                if (wanted >= 0)
                    ownSlot = ownSlot && gain == (slot == wanted ? 1.0f : 0.0f);
                else
                    ownSlot = ownSlot && near(gain, slot == TvSurroundLeft || slot == TvSurroundRight ? kMinus3dB : 0.0f);
            }
            padFolds = padFolds && rows[index].drc == fold[index].drc;
        }
    }
    check(ownSlot, "every channel on its own TV slot at 1, a back center on both surrounds at 0.707");
    check(padFolds, "the GamePad keeps the stereo fold");
    Layout fiveOne({ FL, FR, FC, LFE, SL, SR });
    check(fiveOne.discreteFor(TvSurround, true) && !fiveOne.discreteFor(TvSurround, false) && !fiveOne.discreteFor(TvStereo, true)
            && !fiveOne.discreteFor(TvMono, true),
        "only the surround setting with discrete asked for");
    check(fiveOne.rows(TvSurround, true, true)[3].tv[TvSub] == 1, "the LFE on Sub with AUDIO_LFE_MIX too");
    auto stereo = Layout::standard(2).rows(TvSurround, false, true);
    auto mono = Layout::standard(1).rows(TvSurround, false, true);
    check(!Layout::standard(2).discreteFor(TvSurround, true) && stereo[0].tv[TvLeft] == 1 && stereo[0].tv[TvRight] == 0
            && near(mono[0].tv[TvLeft], kMinus3dB) && mono[0].tv[TvCenter] == 0,
        "plain stereo and mono keep their rows");
    auto bus = fiveOne.withBus({ 0.5f, 1 }).rows(TvSurround, false, true);
    check(near(bus[2].tv[TvCenter], 0.5f) && near(bus[0].drc[0], fiveOne.rows(TvSurround, false, true)[0].drc[0]), "the TV's bus gain scales the slots");

    Layout padFold = fiveOne.withGamePadFold().withBus({ 1, 0.5f });
    auto padRows = padFold.rows(TvSurround, false, true);
    bool padOnly = padFold.supported() && padFold.gamePadFold() && padFold.streamCount() == 6 && padRows.size() == 8;
    for (size_t channel = 0; channel < 6 && padOnly; ++channel)
        padOnly = padRows[channel].drc[0] == 0 && padRows[channel].drc[1] == 0 && padRows[channel].tv == fiveOne.rows(TvSurround, false, true)[channel].tv;
    check(padOnly, "with the GamePad's fold the stream's channels keep their TV slots and leave the GamePad");
    check(padRows[6].drc[0] == 0.5f && padRows[6].drc[1] == 0 && padRows[7].drc[1] == 0.5f && padRows[7].drc[0] == 0
            && padRows[6].tv == Row { }.tv && padRows[7].tv == Row { }.tv,
        "GL and GR only on the GamePad, at its bus gain");
    check(padFold.names() == "FL FR FC LFE SL SR GL GR", "GL and GR named");
    check(!Layout({ Channel::GamePadLeft, Channel::GamePadRight, Channel::FrontLeft }).supported()
            && !Layout({ Channel::FrontLeft, Channel::GamePadLeft }).supported(),
        "GL and GR only as the last two, both of them");

    unsetenv("AUDIO_TV_SURROUND");
    bool unset = tvSurroundFromEnvironment();
    setenv("AUDIO_TV_SURROUND", "0", 1);
    bool off = !tvSurroundFromEnvironment();
    setenv("AUDIO_TV_SURROUND", "1", 1);
    bool on = tvSurroundFromEnvironment();
    unsetenv("AUDIO_TV_SURROUND");
    check(unset && off && on, "AUDIO_TV_SURROUND on when unset, 0 turns it off");

    check(tvOrderName(tvOrderFor(nullptr)) == "012345" && !tvOrderFor(nullptr).note, "the order is 012345 unless set");
    TvOrder swapped = tvOrderFor("014523");
    check(tvOrderName(swapped) == "014523" && !swapped.note && swapped.channel[TvCenter] == 2, "a permutation is taken");
    bool refused = true;
    for (const char* value : { "01234", "0123456", "012344", "01234x", "012346" })
        refused = refused && tvOrderFor(value).note && tvOrderName(tvOrderFor(value)) == "012345";
    check(refused, "short, long, repeated and out of range orders give the default and a note");
}

void fold()
{
    printf("the software fold\n");
    Layout fiveOne({ FL, FR, FC, LFE, SL, SR });
    std::vector<std::vector<float>> planes(6, std::vector<float>(4));
    for (size_t channel = 0; channel < 6; ++channel)
        for (size_t sample = 0; sample < 4; ++sample)
            planes[channel][sample] = 0.1f * (channel + 1) * (sample % 2 ? -1.0f : 1.0f);
    const float* pointers[6];
    for (size_t channel = 0; channel < 6; ++channel)
        pointers[channel] = planes[channel].data();
    float left[4], right[4];
    fiveOne.fold(pointers, 4, left, right, false);
    auto rows = fiveOne.rows(TvStereo, false);
    bool same = true;
    for (size_t sample = 0; sample < 4; ++sample) {
        float wantLeft = 0, wantRight = 0;
        for (size_t channel = 0; channel < 6; ++channel) {
            wantLeft += planes[channel][sample] * rows[channel].tv[0];
            wantRight += planes[channel][sample] * rows[channel].tv[1];
        }
        same = same && near(left[sample], wantLeft, 1e-6f) && near(right[sample], wantRight, 1e-6f);
    }
    check(same, "folds the planes the way AX folds them with the rows");
}

void turnedAway()
{
    printf("layouts the rows don't take\n");
    check(!Layout().supported(), "no channels");
    check(!Layout({ FL, FR, FC, LFE, BL, BR, SL, SR }).supported(), "7.1");
    check(!Layout({ FL, FL }).supported(), "a channel twice");
    check(!Layout({ FL, Channel::Unknown }).supported(), "a channel with no name here");
    check(Layout::standard(1).names() == "FC" && Layout::standard(2).names() == "FL FR", "one channel is the center, two left and right");
}

void loudness()
{
    printf("the level stage\n");
    check(near(makeupFor(Layout({ FL, FR, FC, LFE, SL, SR }).stereo(false)), 1.7071f), "3/2 at -3 dB folds back up by 4.65 dB");
    check(near(makeupFor(Layout({ FL, FR }).stereo(false)), 1), "stereo needs no makeup");
    check(near(makeupFor(Layout({ FC, LFE }).stereo(false)), 1.4142f), "a lone center comes back to full level on each side");

    // 3/2+LFE, bsid 8, acmod 7 (cmixlev and surmixlev follow), lfeon, dialnorm 27.
    uint8_t ac3[10] = { 0x0b, 0x77, 0, 0, 0x14, 8 << 3, 0, 0, 0, 0 };
    // From bit 48: acmod 111, cmixlev 00, surmixlev 00, lfeon 1, dialnorm 11011.
    ac3[6] = 0xe1;
    ac3[7] = 0xd8;
    check(dialnormOf(ac3, sizeof(ac3)) == -27, "dialnorm from an AC-3 3/2+LFE header");
    // E-AC-3 bsid 16 and dialnorm 24 at bits 40 and 45.
    uint8_t eac3[10] = { 0x0b, 0x77, 0, 0, 0, 16 << 3 | 24 >> 2, (24 & 3) << 6, 0, 0, 0 };
    check(dialnormOf(eac3, sizeof(eac3)) == -24, "dialnorm from an E-AC-3 header");
    uint8_t junk[3] = { 0x0b, 0x77, 0 };
    check(dialnormOf(junk, sizeof(junk)) == 0, "no dialnorm from a cut-off header");
    check(near(dialnormGainDb(-27, -24), 3) && near(dialnormGainDb(-31, -24), 0) && near(dialnormGainDb(-1, -24), -12)
            && near(dialnormGainDb(-27, 0), 0),
        "dialnorm gain: -27 to -24 is +3, -31 is none, held to -12, target 0 is off");

    Bus bus = busFor(3);
    check(near(bus.tv, 0.7079f) && near(bus.gamepad, 1), "GamePad trim +3: the TV 3 dB under");
    bus = busFor(-2);
    check(near(bus.tv, 1) && near(bus.gamepad, 0.7943f), "GamePad trim -2: the GamePad 2 dB under");
    auto rows = Layout::standard(2).withBus(busFor(3)).rows(TvStereo, false);
    check(near(rows[0].tv[0], 0.7079f) && near(rows[0].drc[0], 1) && near(rows[1].tv[1], 0.7079f) && rows[1].drc[0] == 0,
        "a folded stereo layout carries the bus gains into its rows");
    check(Layout::standard(2) != Layout::standard(2).withBus(busFor(3)), "a layout with bus gains is a different layout");

    std::vector<float> left(4800), right(4800);
    for (size_t index = 0; index < left.size(); ++index)
        left[index] = right[index] = 1.6f * std::sin(index * 0.05f);
    Limiter limiter;
    limiter.process(left.data(), right.data(), left.size(), 48000);
    float peak = 0;
    for (float sample : left)
        peak = std::max(peak, std::fabs(sample));
    check(peak <= Limiter::kCeiling + 1e-6f && limiter.limited() > 0, "the limiter holds a +4 dBFS sine at -1 dBFS");
    std::vector<float> quiet(4800, 0.25f), quietRight(4800, 0.25f);
    Limiter idle;
    idle.process(quiet.data(), quietRight.data(), quiet.size(), 48000);
    check(!idle.limited() && quiet.back() == 0.25f, "the limiter leaves a signal under the ceiling alone");

    unsetenv("AUDIO_FOLD_GAIN");
    unsetenv("AUDIO_DRC");
    unsetenv("AUDIO_DIALNORM_TARGET");
    unsetenv("AUDIO_GAMEPAD_TRIM_DB");
    auto settings = LoudnessSettings::fromEnvironment();
    check(settings.on && settings.drc == Drc::Light && near(settings.dialogTarget, -24) && near(settings.gamepadTrimDb, 3),
        "defaults: on, DRC light, dialog to -24, GamePad +3 dB");
    setenv("AUDIO_FOLD_GAIN", "0", 1);
    setenv("AUDIO_DRC", "heavy", 1);
    setenv("AUDIO_DIALNORM_TARGET", "off", 1);
    setenv("AUDIO_GAMEPAD_TRIM_DB", "20", 1);
    settings = LoudnessSettings::fromEnvironment();
    check(!settings.on && settings.drc == Drc::Heavy && settings.dialogTarget == 0 && near(settings.gamepadTrimDb, 12),
        "AUDIO_FOLD_GAIN=0, AUDIO_DRC=heavy, AUDIO_DIALNORM_TARGET=off, AUDIO_GAMEPAD_TRIM_DB held to 12");
    setenv("AUDIO_DRC", "off", 1);
    setenv("AUDIO_DIALNORM_TARGET", "-20", 1);
    setenv("AUDIO_GAMEPAD_TRIM_DB", "-1.5", 1);
    settings = LoudnessSettings::fromEnvironment();
    check(settings.drc == Drc::Off && near(settings.dialogTarget, -20) && near(settings.gamepadTrimDb, -1.5),
        "AUDIO_DRC=off, a dialog target of -20, a GamePad trim of -1.5");
    unsetenv("AUDIO_FOLD_GAIN");
    unsetenv("AUDIO_DRC");
    unsetenv("AUDIO_DIALNORM_TARGET");
    unsetenv("AUDIO_GAMEPAD_TRIM_DB");
}

} // namespace

int main(int argc, char** argv)
{
    bool swapped = argc > 1 && !strcmp(argv[1], "--swap-channels");
    everyMode(swapped);
    if (!swapped) {
        numbers();
        lfe();
        monoTv();
        surroundTv();
        fold();
        turnedAway();
        loudness();
    }
    printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
