// The level of AC-3 5.1 against AAC stereo at the TV and the GamePad, through the real decoder,
// fold, level stage and mix rows, mixed and clamped to 16 bits the way AX mixes them.
//   level-test DIR
// DIR holds the clips make-level-clips.py makes: level-pink, level-speech and level-film, each as
// .ac3 and .m4a. Every clip runs without the level stage (the rows fold, as before) and with it.
// The table gives RMS and an integrated loudness (BS.1770, K-weighted and gated) for each output.
// It fails when AAC comes out different with the stage on, when pink AC-3 at the GamePad isn't
// within 1 dB of pink AAC there, when the film mix clips or goes past the limiter's ceiling, when
// the film's dialnorm isn't read, when the stage doesn't make AC-3 louder, when AUDIO_FOLD_GAIN=0
// doesn't give the old levels back, or when AUDIO_GAMEPAD_TRIM_DB=0 doesn't put the TV level with
// the GamePad. Each AC-3 clip also plays to a surround TV, where the TV's six channels have to come
// out the same with the stage as without it, and the GamePad's own fold the same as the GamePad
// beside a stereo TV.

#include "AudioDecoder.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/mem.h>
}

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

std::vector<uint8_t> readFile(const std::string& path)
{
    std::vector<uint8_t> bytes;
    FILE* file = fopen(path.c_str(), "rb");
    if (!file)
        return bytes;
    uint8_t buffer[65536];
    size_t read;
    while ((read = fread(buffer, 1, sizeof(buffer), file)))
        bytes.insert(bytes.end(), buffer, buffer + read);
    fclose(file);
    return bytes;
}

struct Memory {
    std::vector<uint8_t> bytes;
    size_t at { 0 };
};

int readMemory(void* opaque, uint8_t* buffer, int size)
{
    auto* memory = static_cast<Memory*>(opaque);
    size_t count = std::min(static_cast<size_t>(size), memory->bytes.size() - memory->at);
    if (!count)
        return AVERROR_EOF;
    memcpy(buffer, memory->bytes.data() + memory->at, count);
    memory->at += count;
    return static_cast<int>(count);
}

int64_t seekMemory(void* opaque, int64_t offset, int whence)
{
    auto* memory = static_cast<Memory*>(opaque);
    if (whence == AVSEEK_SIZE)
        return static_cast<int64_t>(memory->bytes.size());
    int64_t base = (whence & ~AVSEEK_FORCE) == SEEK_CUR ? static_cast<int64_t>(memory->at)
        : (whence & ~AVSEEK_FORCE) == SEEK_END ? static_cast<int64_t>(memory->bytes.size()) : 0;
    if (base + offset < 0 || base + offset > static_cast<int64_t>(memory->bytes.size()))
        return AVERROR(EINVAL);
    memory->at = static_cast<size_t>(base + offset);
    return base + offset;
}

struct Input {
    Memory memory;
    AVIOContext* io { nullptr };
    AVFormatContext* format { nullptr };
    int streamIndex { -1 };

    ~Input()
    {
        avformat_close_input(&format);
        if (io) {
            av_freep(&io->buffer);
            avio_context_free(&io);
        }
    }

    bool open(const std::string& path)
    {
        memory.bytes = readFile(path);
        if (memory.bytes.empty())
            return false;
        auto* buffer = static_cast<uint8_t*>(av_malloc(4096));
        io = avio_alloc_context(buffer, 4096, 0, &memory, readMemory, nullptr, seekMemory);
        format = avformat_alloc_context();
        format->pb = io;
        if (avformat_open_input(&format, nullptr, nullptr, nullptr) < 0 || avformat_find_stream_info(format, nullptr) < 0)
            return false;
        streamIndex = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
        return streamIndex >= 0;
    }
};

// How a clip plays: to a stereo TV without the level stage or with it, or to a surround TV with
// the TV's channels discrete and the GamePad's fold without the stage or with its own planes.
enum class Stage {
    None,
    Stereo,
    SurroundNone,
    SurroundGamePad,
};

// What AX puts out on the TV's and the GamePad's left and right, each sample clamped to 16 bits,
// and on every TV slot.
struct Outputs {
    std::vector<float> tv[2];
    std::vector<float> slots[6];
    std::vector<float> gamepad[2];
    size_t clipped { 0 };
    float peak { 0 };
    bool folded { false };
    std::string note;
    std::string layout;
};

float toAx(float sample, Outputs& out)
{
    float scaled = std::lrint(sample * 32768.0f);
    if (scaled > 32767 || scaled < -32768)
        ++out.clipped;
    out.peak = std::max(out.peak, std::fabs(sample));
    return std::clamp(scaled, -32768.0f, 32767.0f) / 32768.0f;
}

bool play(const std::string& path, Stage stage, Outputs& out)
{
    bool surround = stage == Stage::SurroundNone || stage == Stage::SurroundGamePad;
    Input input;
    if (!input.open(path)) {
        printf("%s: avformat can't open it\n", path.c_str());
        return false;
    }
    AVStream* stream = input.format->streams[input.streamIndex];
    Media::AudioDecoder decoder;
    decoder.keepLayout(true);
    if (stage == Stage::Stereo)
        decoder.foldLoud(Media::Audio::LoudnessSettings::fromEnvironment());
    else if (stage == Stage::SurroundGamePad)
        decoder.gamePadFold(Media::Audio::LoudnessSettings::fromEnvironment());
    if (!decoder.open(stream->codecpar, stream->time_base.num, stream->time_base.den)) {
        printf("%s: AudioDecoder didn't open: %s\n", path.c_str(), decoder.error().c_str());
        return false;
    }
    std::vector<Media::AudioFrame> frames;
    AVPacket* packet = av_packet_alloc();
    bool ok = true;
    while (av_read_frame(input.format, packet) >= 0) {
        if (packet->stream_index == input.streamIndex && !decoder.decode(packet, frames))
            ok = false;
        av_packet_unref(packet);
    }
    av_packet_free(&packet);
    ok = decoder.flush(frames) && ok;
    for (const auto& frame : frames) {
        auto rows = frame.layout.rows(surround ? Media::Audio::TvSurround : Media::Audio::TvStereo, false, surround);
        for (uint32_t sample = 0; sample < frame.samples; ++sample) {
            float tv[6] = { }, gamepad[2] = { };
            for (uint32_t channel = 0; channel < frame.channels; ++channel) {
                float value = frame.channel(channel)[sample];
                for (int slot = 0; slot < 6; ++slot)
                    tv[slot] += value * rows[channel].tv[slot];
                for (int side = 0; side < 2; ++side)
                    gamepad[side] += value * rows[channel].drc[side];
            }
            for (int slot = 0; slot < 6; ++slot) {
                float value = toAx(tv[slot], out);
                out.slots[slot].push_back(value);
                if (slot < 2)
                    out.tv[slot].push_back(value);
            }
            for (int side = 0; side < 2; ++side)
                out.gamepad[side].push_back(toAx(gamepad[side], out));
        }
    }
    out.folded = decoder.folded();
    out.note = decoder.foldNote();
    out.layout = frames.empty() ? "" : frames.front().layout.names();
    return ok && !frames.empty();
}

double rmsDb(const std::vector<float>* sides)
{
    double sum = 0;
    size_t count = 0;
    for (int side = 0; side < 2; ++side) {
        for (float sample : sides[side])
            sum += static_cast<double>(sample) * sample;
        count += sides[side].size();
    }
    return 10 * std::log10(std::max(sum / std::max<size_t>(count, 1), 1e-12));
}

// BS.1770 integrated loudness of a stereo pair at 48 kHz: K-weighting, 400 ms blocks at 100 ms
// steps, the -70 LUFS gate, then the gate 10 LU under the first pass.
double lufs(const std::vector<float>* sides)
{
    std::vector<double> weighted[2];
    for (int side = 0; side < 2; ++side) {
        const double b1[3] = { 1.53512485958697, -2.69169618940638, 1.19839281085285 };
        const double a1[3] = { 1, -1.69065929318241, 0.73248077421585 };
        const double b2[3] = { 1, -2, 1 };
        const double a2[3] = { 1, -1.99004745483398, 0.99007225036621 };
        double x1[2] = { }, y1[2] = { }, x2[2] = { }, y2[2] = { };
        for (float sample : sides[side]) {
            double in = sample;
            double mid = b1[0] * in + b1[1] * x1[0] + b1[2] * x1[1] - a1[1] * y1[0] - a1[2] * y1[1];
            x1[1] = x1[0];
            x1[0] = in;
            y1[1] = y1[0];
            y1[0] = mid;
            double out = b2[0] * mid + b2[1] * x2[0] + b2[2] * x2[1] - a2[1] * y2[0] - a2[2] * y2[1];
            x2[1] = x2[0];
            x2[0] = mid;
            y2[1] = y2[0];
            y2[0] = out;
            weighted[side].push_back(out * out);
        }
    }
    const size_t block = 19200, step = 4800;
    std::vector<double> blocks;
    for (size_t start = 0; start + block <= weighted[0].size(); start += step) {
        double power = 0;
        for (int side = 0; side < 2; ++side) {
            double sum = 0;
            for (size_t index = start; index < start + block; ++index)
                sum += weighted[side][index];
            power += sum / block;
        }
        blocks.push_back(power);
    }
    auto gated = [&](double floor) {
        double sum = 0;
        size_t count = 0;
        for (double power : blocks) {
            if (-0.691 + 10 * std::log10(std::max(power, 1e-12)) > floor) {
                sum += power;
                ++count;
            }
        }
        return count ? -0.691 + 10 * std::log10(sum / count) : -70.0;
    };
    double first = gated(-70);
    return gated(first - 10);
}

struct Measure {
    double tvRms, tvLufs, gamepadRms, gamepadLufs, peakDb;
    size_t clipped;
};

Measure measure(const Outputs& out)
{
    return { rmsDb(out.tv), lufs(out.tv), rmsDb(out.gamepad), lufs(out.gamepad), 20 * std::log10(std::max(out.peak, 1e-9f)), out.clipped };
}

void row(const char* clip, const char* codec, const char* stage, const Measure& m)
{
    printf("| %-6s | %-4s | %-6s | %6.2f | %6.2f | %6.2f | %6.2f | %6.2f | %zu |\n", clip, codec, stage, m.tvRms, m.tvLufs, m.gamepadRms,
        m.gamepadLufs, m.peakDb, m.clipped);
}

bool same(const Outputs& a, const Outputs& b)
{
    for (int side = 0; side < 2; ++side) {
        if (a.tv[side] != b.tv[side] || a.gamepad[side] != b.gamepad[side])
            return false;
    }
    return true;
}

bool sameSlots(const Outputs& a, const Outputs& b)
{
    for (int slot = 0; slot < 6; ++slot) {
        if (a.slots[slot] != b.slots[slot])
            return false;
    }
    return true;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: level-test DIR\n");
        return 2;
    }
    std::string directory = argv[1];
    bool ok = true;
    printf("| clip   | in   | stage  | TV RMS | TV LUFS | GP RMS | GP LUFS | peak dBFS | clipped |\n");
    printf("|---|---|---|---|---|---|---|---|---|\n");
    Measure pinkAac { }, pinkAc3 { };
    for (const char* clip : { "pink", "speech", "film" }) {
        Outputs aacBefore, aacAfter, ac3Before, ac3After;
        std::string base = directory + "/level-" + clip;
        Outputs surroundBefore, surroundAfter;
        if (!play(base + ".m4a", Stage::None, aacBefore) || !play(base + ".m4a", Stage::Stereo, aacAfter)
            || !play(base + ".ac3", Stage::None, ac3Before) || !play(base + ".ac3", Stage::Stereo, ac3After)
            || !play(base + ".ac3", Stage::SurroundNone, surroundBefore) || !play(base + ".ac3", Stage::SurroundGamePad, surroundAfter)) {
            ok = false;
            continue;
        }
        Measure aac = measure(aacAfter), before = measure(ac3Before), after = measure(ac3After);
        row(clip, "AAC", "either", aac);
        row(clip, "AC-3", "before", before);
        row(clip, "AC-3", "after", after);
        Measure padBefore = measure(surroundBefore), padAfter = measure(surroundAfter);
        row(clip, "AC-3", "5.1 TV", padBefore);
        row(clip, "AC-3", "5.1 GP", padAfter);
        if (!sameSlots(surroundBefore, surroundAfter)) {
            printf("%s: a surround TV's channels changed with the GamePad's fold (wrong)\n", clip);
            ok = false;
        }
        if (!surroundAfter.folded || surroundAfter.layout.find("GL GR") == std::string::npos) {
            printf("%s: no GamePad fold beside a surround TV, layout %s (wrong)\n", clip, surroundAfter.layout.c_str());
            ok = false;
        }
        if (surroundAfter.gamepad[0] != ac3After.gamepad[0] || surroundAfter.gamepad[1] != ac3After.gamepad[1]) {
            printf("%s: the GamePad beside a surround TV isn't what it plays beside a stereo TV (wrong)\n", clip);
            ok = false;
        }
        if (padAfter.gamepadLufs < padBefore.gamepadLufs + 4) {
            printf("%s: AC-3 at the GamePad beside a surround TV is only %.2f dB louder (wrong)\n", clip, padAfter.gamepadLufs - padBefore.gamepadLufs);
            ok = false;
        }
        if (!same(aacBefore, aacAfter) || aacAfter.folded) {
            printf("%s: AAC stereo changed with the level stage on (wrong)\n", clip);
            ok = false;
        }
        if (!ac3After.folded || ac3Before.folded) {
            printf("%s: the AC-3 clip %s through the level stage (wrong)\n", clip, ac3After.folded ? "went" : "didn't go");
            ok = false;
        }
        if (after.gamepadLufs < before.gamepadLufs + 4) {
            printf("%s: AC-3 at the GamePad is only %.2f dB louder with the stage (wrong)\n", clip, after.gamepadLufs - before.gamepadLufs);
            ok = false;
        }
        if (after.clipped || after.peakDb > 20 * std::log10(Media::Audio::Limiter::kCeiling) + 0.1) {
            printf("%s: AC-3 peaks at %.2f dBFS with %zu clipped samples through the stage (wrong)\n", clip, after.peakDb, after.clipped);
            ok = false;
        }
        if (!strcmp(clip, "pink")) {
            pinkAac = aac;
            pinkAc3 = after;
        }
        if (!strcmp(clip, "film")) {
            printf("film: %s\n", ac3After.note.c_str());
            printf("film beside a surround TV: %s\n", surroundAfter.note.c_str());
            if (ac3After.note.find("dialnorm -27 to -24 +3.0 dB") == std::string::npos) {
                printf("film: dialnorm -27 wasn't read or applied (wrong)\n");
                ok = false;
            }
        }
    }
    Outputs off, plain, flat;
    setenv("AUDIO_FOLD_GAIN", "0", 1);
    bool played = play(directory + "/level-pink.ac3", Stage::Stereo, off);
    unsetenv("AUDIO_FOLD_GAIN");
    played = played && play(directory + "/level-pink.ac3", Stage::None, plain);
    setenv("AUDIO_GAMEPAD_TRIM_DB", "0", 1);
    played = played && play(directory + "/level-pink.ac3", Stage::Stereo, flat);
    unsetenv("AUDIO_GAMEPAD_TRIM_DB");
    if (!played || off.folded || !same(off, plain)) {
        printf("AUDIO_FOLD_GAIN=0 didn't give the levels without the stage (wrong)\n");
        ok = false;
    }
    Measure even = measure(flat);
    printf("AUDIO_GAMEPAD_TRIM_DB=0: pink AC-3 at %.2f LUFS on the TV and %.2f on the GamePad\n", even.tvLufs, even.gamepadLufs);
    if (std::fabs(even.tvLufs - even.gamepadLufs) > 0.01 || std::fabs(even.gamepadLufs - pinkAc3.gamepadLufs) > 0.01) {
        printf("AUDIO_GAMEPAD_TRIM_DB=0 didn't bring the TV up to the GamePad (wrong)\n");
        ok = false;
    }
    double gap = pinkAc3.gamepadLufs - pinkAac.gamepadLufs;
    printf("pink at the GamePad: AC-3 %.2f LUFS, AAC %.2f LUFS, %+.2f dB\n", pinkAc3.gamepadLufs, pinkAac.gamepadLufs, gap);
    if (std::fabs(gap) > 1) {
        printf("pink: AC-3 isn't within 1 dB of AAC at the GamePad (wrong)\n");
        ok = false;
    }
    printf("%s\n", ok ? "ok" : "FAILED");
    return ok ? 0 : 1;
}
