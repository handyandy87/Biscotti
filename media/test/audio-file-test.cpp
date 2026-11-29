// AudioFile.h against FFmpeg's own decode of the same files, and its WAV reader against WAVs made
// here. The reference path is the one the ffmpeg program takes: avformat probes the file, finds
// the stream info and hands the packets with their side data to the decoder, and one swresample
// changes the channels and the rate together, with the same full-scale downmix AudioDecoder asks
// for.
//
//   audio-file-test <m4a> <mp3> <wav of the same sound as the mp3>

#include "AudioFile.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/mem.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
}

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using Media::DecodedAudio;

static int failures;

static void check(bool ok, const std::string& what)
{
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok)
        ++failures;
}

static std::vector<uint8_t> readFile(const char* path)
{
    std::ifstream file(path, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

struct Memory {
    const std::vector<uint8_t>* bytes;
    int64_t position;
};

static int readMemory(void* opaque, uint8_t* buffer, int size)
{
    auto* memory = static_cast<Memory*>(opaque);
    int64_t left = static_cast<int64_t>(memory->bytes->size()) - memory->position;
    if (left <= 0)
        return AVERROR_EOF;
    int count = static_cast<int>(std::min<int64_t>(left, size));
    std::memcpy(buffer, memory->bytes->data() + memory->position, count);
    memory->position += count;
    return count;
}

static int64_t seekMemory(void* opaque, int64_t offset, int whence)
{
    auto* memory = static_cast<Memory*>(opaque);
    int64_t size = static_cast<int64_t>(memory->bytes->size());
    if ((whence & ~AVSEEK_FORCE) == AVSEEK_SIZE)
        return size;
    int64_t base = whence == SEEK_CUR ? memory->position : whence == SEEK_END ? size : 0;
    memory->position = base + offset;
    return memory->position;
}

// The file through FFmpeg alone, as planar float with at most two channels at rate, or the
// file's own rate for 0.
static bool reference(const std::vector<uint8_t>& bytes, int rate, DecodedAudio& out)
{
    Memory memory { &bytes, 0 };
    auto* buffer = static_cast<uint8_t*>(av_malloc(65536));
    AVIOContext* io = avio_alloc_context(buffer, 65536, 0, &memory, readMemory, nullptr, seekMemory);
    AVFormatContext* format = avformat_alloc_context();
    format->pb = io;
    if (avformat_open_input(&format, nullptr, nullptr, nullptr) < 0 || avformat_find_stream_info(format, nullptr) < 0)
        return false;
    const AVCodec* codec = nullptr;
    int index = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, &codec, 0);
    if (index < 0)
        return false;
    AVCodecContext* context = avcodec_alloc_context3(codec);
    avcodec_parameters_to_context(context, format->streams[index]->codecpar);
    context->pkt_timebase = format->streams[index]->time_base;
    if (avcodec_open2(context, codec, nullptr) < 0)
        return false;

    SwrContext* swr = nullptr;
    AVPacket* packet = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    auto take = [&](AVFrame* from) {
        if (!swr) {
            AVChannelLayout layout;
            av_channel_layout_default(&layout, std::min(from->ch_layout.nb_channels, 2));
            out.sampleRate = rate ? rate : from->sample_rate;
            out.channels.resize(layout.nb_channels);
            swr_alloc_set_opts2(&swr, &layout, AV_SAMPLE_FMT_FLTP, out.sampleRate, &from->ch_layout,
                static_cast<AVSampleFormat>(from->format), from->sample_rate, 0, nullptr);
            av_opt_set_double(swr, "rematrix_maxval", 1.0, 0);
            swr_init(swr);
        }
        int room = swr_get_out_samples(swr, from ? from->nb_samples : 0) + 1;
        std::vector<std::vector<float>> planes(out.channels.size(), std::vector<float>(room));
        std::vector<uint8_t*> pointers;
        for (auto& plane : planes)
            pointers.push_back(reinterpret_cast<uint8_t*>(plane.data()));
        int made = swr_convert(swr, pointers.data(), room, from ? const_cast<const uint8_t**>(from->extended_data) : nullptr,
            from ? from->nb_samples : 0);
        for (size_t channel = 0; channel < planes.size() && made > 0; ++channel)
            out.channels[channel].insert(out.channels[channel].end(), planes[channel].begin(), planes[channel].begin() + made);
    };
    auto drain = [&] {
        while (avcodec_receive_frame(context, frame) >= 0) {
            take(frame);
            av_frame_unref(frame);
        }
    };
    while (av_read_frame(format, packet) >= 0) {
        if (packet->stream_index == index) {
            avcodec_send_packet(context, packet);
            drain();
        }
        av_packet_unref(packet);
    }
    avcodec_send_packet(context, nullptr);
    drain();
    if (swr)
        take(nullptr);
    swr_free(&swr);
    av_frame_free(&frame);
    av_packet_free(&packet);
    avcodec_free_context(&context);
    avformat_close_input(&format);
    av_freep(&io->buffer);
    avio_context_free(&io);
    return out.frames() > 0;
}

static float largestDifference(const DecodedAudio& a, const DecodedAudio& b)
{
    float largest = 0;
    size_t frames = std::min(a.frames(), b.frames());
    for (size_t channel = 0; channel < a.channels.size() && channel < b.channels.size(); ++channel) {
        for (size_t index = 0; index < frames; ++index)
            largest = std::max(largest, std::fabs(a.channels[channel][index] - b.channels[channel][index]));
    }
    return largest;
}

static void compareWithFfmpeg(const char* name, const std::vector<uint8_t>& bytes, uint32_t rate, float tolerance)
{
    DecodedAudio ours;
    DecodedAudio theirs;
    std::string error;
    std::string what = std::string(name) + (rate ? " at " + std::to_string(rate) + " Hz" : " at its own rate");
    bool decoded = Media::decodeAudioFile(bytes.data(), bytes.size(), rate, false, ours, error);
    check(decoded, what + " decodes" + (decoded ? "" : ": " + error));
    check(reference(bytes, static_cast<int>(rate), theirs), what + " decodes through FFmpeg alone");
    if (!decoded || !theirs.frames())
        return;
    char line[256];
    std::snprintf(line, sizeof(line), "%s: %zu frames of %zu channels at %u Hz, FFmpeg %zu of %zu at %u Hz", what.c_str(), ours.frames(),
        ours.channels.size(), ours.sampleRate, theirs.frames(), theirs.channels.size(), theirs.sampleRate);
    check(ours.frames() == theirs.frames() && ours.channels.size() == theirs.channels.size() && ours.sampleRate == theirs.sampleRate,
        line);
    float difference = largestDifference(ours, theirs);
    std::snprintf(line, sizeof(line), "%s: largest difference from FFmpeg %.3g, at most %.3g", what.c_str(), difference, tolerance);
    check(difference <= tolerance, line);
}

static void putLe(std::vector<uint8_t>& out, uint32_t value, int bytes)
{
    for (int byte = 0; byte < bytes; ++byte)
        out.push_back(static_cast<uint8_t>(value >> (8 * byte)));
}

// A WAV of the given samples, interleaved, as tag and bits. Extensible puts the tag in the subformat.
static std::vector<uint8_t> makeWav(uint32_t tag, uint32_t bits, uint32_t channels, uint32_t rate, const std::vector<double>& samples,
    bool extensible)
{
    std::vector<uint8_t> data;
    for (double sample : samples) {
        if (tag == 3 && bits == 32) {
            float value = static_cast<float>(sample);
            uint32_t word;
            std::memcpy(&word, &value, 4);
            putLe(data, word, 4);
        } else if (bits == 8)
            putLe(data, static_cast<uint32_t>(std::lround(sample * 128 + 128)), 1);
        else
            putLe(data, static_cast<uint32_t>(static_cast<int32_t>(std::lround(sample * std::ldexp(1.0, bits - 1)))), bits / 8);
    }
    std::vector<uint8_t> format;
    putLe(format, extensible ? 0xfffe : tag, 2);
    putLe(format, channels, 2);
    putLe(format, rate, 4);
    putLe(format, rate * channels * bits / 8, 4);
    putLe(format, channels * bits / 8, 2);
    putLe(format, bits, 2);
    if (extensible) {
        putLe(format, 22, 2);
        putLe(format, bits, 2);
        putLe(format, 3, 4);
        putLe(format, tag, 2);
        static const uint8_t kGuidRest[] = { 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 };
        format.insert(format.end(), kGuidRest, kGuidRest + sizeof(kGuidRest));
    }
    std::vector<uint8_t> file = { 'R', 'I', 'F', 'F' };
    putLe(file, static_cast<uint32_t>(4 + 8 + format.size() + 8 + 6 + 8 + data.size()), 4);
    file.insert(file.end(), { 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ' });
    putLe(file, static_cast<uint32_t>(format.size()), 4);
    file.insert(file.end(), format.begin(), format.end());
    // A chunk the reader has to go past, with an odd size and its pad byte.
    file.insert(file.end(), { 'L', 'I', 'S', 'T' });
    putLe(file, 5, 4);
    file.insert(file.end(), { 'I', 'N', 'F', 'O', 'x', 0 });
    file.insert(file.end(), { 'd', 'a', 't', 'a' });
    putLe(file, static_cast<uint32_t>(data.size()), 4);
    file.insert(file.end(), data.begin(), data.end());
    return file;
}

static void checkWavs()
{
    std::vector<double> samples = { 0, 0.5, -0.5, 0.25, 0.75, -0.75, -1, 0.125 };
    struct Case {
        const char* name;
        uint32_t tag;
        uint32_t bits;
        bool extensible;
        double tolerance;
    };
    const Case cases[] = {
        { "8-bit", 1, 8, false, 1.0 / 128 },
        { "16-bit", 1, 16, false, 1.0 / 32768 },
        { "24-bit", 1, 24, false, 1.0 / 8388608 },
        { "32-bit", 1, 32, false, 1e-7 },
        { "float", 3, 32, false, 0 },
        { "extensible 16-bit", 1, 16, true, 1.0 / 32768 },
    };
    for (auto& test : cases) {
        auto file = makeWav(test.tag, test.bits, 2, 22050, samples, test.extensible);
        DecodedAudio audio;
        std::string error;
        bool read = Media::readWav(file.data(), file.size(), audio, error);
        check(read, std::string("a stereo ") + test.name + " WAV reads" + (read ? "" : ": " + error));
        if (!read)
            continue;
        bool same = audio.sampleRate == 22050 && audio.channels.size() == 2 && audio.frames() == 4;
        for (size_t index = 0; same && index < samples.size(); ++index)
            same = std::fabs(audio.channels[index % 2][index / 2] - samples[index]) <= test.tolerance;
        check(same, std::string("the ") + test.name + " WAV's samples come out in their channels");
    }

    auto file = makeWav(1, 16, 2, 22050, samples, false);
    DecodedAudio mono;
    std::string error;
    Media::decodeAudioFile(file.data(), file.size(), 0, true, mono, error);
    check(mono.channels.size() == 1 && mono.frames() == 4 && std::fabs(mono.channels[0][0] - 0.25f) < 1e-4
            && std::fabs(mono.channels[0][1] + 0.125f) < 1e-4,
        "mixing to mono averages the channels");

    std::vector<double> second(44100);
    for (size_t index = 0; index < second.size(); ++index)
        second[index] = 0.5 * std::sin(2 * M_PI * 440 * index / 44100.0);
    file = makeWav(1, 16, 1, 44100, second, false);
    DecodedAudio resampled;
    bool decoded = Media::decodeAudioFile(file.data(), file.size(), 48000, false, resampled, error);
    char line[160];
    std::snprintf(line, sizeof(line), "a second at 44100 Hz comes out as %zu frames at 48000 Hz", resampled.frames());
    check(decoded && resampled.sampleRate == 48000 && resampled.frames() >= 47999 && resampled.frames() <= 48001, line);
    // The tone's peak stays where it was after the filter has settled.
    float peak = 0;
    for (size_t index = 1000; index < resampled.frames() && index < 47000; ++index)
        peak = std::max(peak, std::fabs(resampled.channels[0][index]));
    std::snprintf(line, sizeof(line), "the resampled tone peaks at %.4f", peak);
    check(peak > 0.49f && peak < 0.51f, line);

    std::vector<uint8_t> junk = { 'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E' };
    check(!Media::decodeAudioFile(junk.data(), junk.size(), 0, false, mono, error), "a WAV with no chunks is refused: " + error);
    file = makeWav(1, 16, 1, 1, second, false);
    check(!Media::decodeAudioFile(file.data(), file.size(), 48000, false, resampled, error),
        "a WAV at 1 Hz is refused: " + error);
    std::vector<uint8_t> text(100, 'x');
    check(!Media::decodeAudioFile(text.data(), text.size(), 0, false, mono, error), "bytes that are no audio are refused: " + error);
}

// An 8-bit mono WAV of silence, frames long, made without a list of samples.
static std::vector<uint8_t> silentWav(uint32_t rate, size_t frames)
{
    auto file = makeWav(1, 8, 1, rate, { 0 }, false);
    size_t header = file.size() - 1;
    file.resize(header + frames, 128);
    for (int byte = 0; byte < 4; ++byte) {
        file[header - 4 + byte] = static_cast<uint8_t>(frames >> (8 * byte));
        file[4 + byte] = static_cast<uint8_t>((file.size() - 8) >> (8 * byte));
    }
    return file;
}

// What a file decodes to is held to 128 MiB of float, read straight or after a rate change.
static void checkBudget()
{
    DecodedAudio audio;
    std::string error;
    auto file = silentWav(48000, 1 << 20);
    check(Media::decodeAudioFile(file.data(), file.size(), 0, false, audio, error) && audio.frames() == 1 << 20,
        "a million frames of WAV decode");
    file = silentWav(48000, 34 * 1000 * 1000);
    check(!Media::decodeAudioFile(file.data(), file.size(), 0, false, audio, error) && error.find("128 MB") != std::string::npos,
        "34 million frames of WAV are refused: " + error);
    file = silentWav(3000, 2100 * 1000);
    error.clear();
    check(!Media::decodeAudioFile(file.data(), file.size(), 48000, false, audio, error) && error.find("128 MB") != std::string::npos,
        "2.1 million frames at 3000 Hz, 33.6 million at 48000 Hz, are refused: " + error);
    file = silentWav(24000, 12 * 1000 * 1000);
    error.clear();
    check(!Media::decodeAudioFile(file.data(), file.size(), 48000, false, audio, error) && error.find("128 MB") != std::string::npos,
        "12 million frames at 24000 Hz, held with their 24 million at 48000 Hz, are refused: " + error);
    file = silentWav(24000, 1 << 20);
    check(Media::decodeAudioFile(file.data(), file.size(), 48000, false, audio, error) && audio.frames() > 2000000,
        "a million frames at 24000 Hz resample");
}

int main(int argc, char** argv)
{
    if (argc != 4) {
        std::fprintf(stderr, "usage: %s <m4a> <mp3> <wav of the same sound as the mp3>\n", argv[0]);
        return 2;
    }
    av_log_set_level(AV_LOG_ERROR);
    auto m4a = readFile(argv[1]);
    auto mp3 = readFile(argv[2]);
    auto wav = readFile(argv[3]);
    check(!m4a.empty() && !mp3.empty() && !wav.empty(), "the three files read");

    // Both files are 48 kHz. At their own rate nothing changes but the M4A's downmix, so they
    // match FFmpeg to the bit or near it. At 44.1 kHz FFmpeg changes the channels and the rate in
    // one pass and AudioFile in two, which leaves differences near float rounding.
    compareWithFfmpeg("the M4A", m4a, 0, 1e-6f);
    compareWithFfmpeg("the M4A", m4a, 44100, 1e-4f);
    compareWithFfmpeg("the MP3", mp3, 0, 0);
    compareWithFfmpeg("the MP3", mp3, 44100, 1e-4f);

    // The MP3's LAME header names its priming and padding, so without them it's as long as the WAV.
    DecodedAudio fromMp3;
    DecodedAudio fromWav;
    std::string error;
    Media::decodeAudioFile(mp3.data(), mp3.size(), 0, false, fromMp3, error);
    Media::decodeAudioFile(wav.data(), wav.size(), 0, false, fromWav, error);
    char line[160];
    std::snprintf(line, sizeof(line), "the MP3 comes out %zu frames long, its WAV %zu", fromMp3.frames(), fromWav.frames());
    check(fromMp3.frames() == fromWav.frames(), line);

    checkWavs();
    checkBudget();

    std::printf("%s\n", failures ? "audio-file-test: FAILED" : "audio-file-test: all passed");
    return failures ? 1 : 0;
}
