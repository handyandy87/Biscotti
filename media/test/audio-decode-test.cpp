// Checks Media::AudioDecoder on the Mac:
//
//   audio-decode-test --five-one FILE [--center-lfe FILE] init.mp4 segment...
//   audio-decode-test --clips DIR [--swap-channels]
//
// The fragmented MP4's AAC goes through AudioDecoder, opened from a codec id and the track's
// AudioSpecificConfig, and through AacDecoder. After the same int16 conversion every sample has to
// match, with the same rate and channel count, and every frame has to keep its packet's PTS.
// --five-one takes a 5.1 E-AC-3 file, opens it with avformat and AudioDecoder from the stream's
// codecpar, and checks it comes out stereo. The file has one tone a channel, FL 440 Hz, FR 660,
// FC 880, LFE 110, SL 1320 and SR 1760, so the left has to hold FL, FC and SL, the right FR, FC
// and SR, the center has to sit evenly in both and the LFE in neither. --center-lfe takes a two
// channel AC-3 file, FC 880 Hz and LFE 110, that has to come out the same way: the center evenly
// in both and the LFE in neither. --clips decodes the layout clips in DIR (AC-3 in every acmod with
// and without LFE, E-AC-3 5.1, AAC 7.1, 44.1 kHz and the level pair) and checks the native channel
// layout, each channel's tone in its own plane, the clicks for skew, the stereo mix and the 1/0 level
// against 1/0+LFE. It also decodes each clip up to 5.1 with the layout kept and mixes it with the rows
// AX gets, from Audio::Layout: each tone on its own side, the stream's levels read, the TV's mono
// setting, the LFE switch, and 1/0 at the same level as 1/0+LFE. --swap-channels swaps the first two
// planes after decoding, which has to fail.
// Exits 1 on any failure.

#include "AacDecoder.h"
#include "AudioDecoder.h"
#include "Fmp4Demuxer.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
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

std::vector<uint8_t> readFile(const char* path)
{
    std::vector<uint8_t> bytes;
    FILE* file = fopen(path, "rb");
    if (!file)
        return bytes;
    uint8_t buffer[65536];
    size_t read;
    while ((read = fread(buffer, 1, sizeof(buffer), file)))
        bytes.insert(bytes.end(), buffer, buffer + read);
    fclose(file);
    return bytes;
}

// The same conversion as AacDecoder's.
int16_t toPcm(float sample)
{
    float scaled = sample * 32768.0f;
    if (scaled >= 32767.0f)
        return 32767;
    if (scaled <= -32768.0f)
        return -32768;
    return static_cast<int16_t>(scaled >= 0 ? scaled + 0.5f : scaled - 0.5f);
}

// The amplitude of one frequency in samples, by Goertzel.
double amplitude(const std::vector<float>& samples, double frequency, double rate)
{
    double coefficient = 2 * std::cos(2 * M_PI * frequency / rate);
    double previous = 0, before = 0;
    for (float sample : samples) {
        double current = sample + coefficient * previous - before;
        before = previous;
        previous = current;
    }
    double power = previous * previous + before * before - coefficient * previous * before;
    return 2 * std::sqrt(std::max(power, 0.0)) / samples.size();
}

bool checkAac(const std::vector<const char*>& inputs)
{
    Media::AacDecoder aac;
    Media::AudioDecoder decoder;
    std::vector<int16_t> theirs;
    std::vector<int16_t> ours;
    std::vector<Media::AudioFrame> frames;
    std::vector<int64_t> packetPts;
    unsigned packets = 0;
    unsigned failures = 0;
    bool opened = false;
    Media::Fmp4Demuxer* demuxerPointer = nullptr;
    Media::Fmp4Demuxer demuxer([&](Media::Sample&& sample) {
        const Media::Track* track = demuxerPointer->track(sample.trackId);
        if (!track || track->kind != Media::TrackKind::Audio)
            return;
        if (!opened) {
            opened = true;
            if (!aac.open(track->audioConfig) || !decoder.open(AV_CODEC_ID_AAC, track->audioConfig)) {
                printf("can't open the decoders: %s / %s\n", aac.error().c_str(), decoder.error().c_str());
                exit(1);
            }
            printf("opened: %u Hz, %u channels\n", decoder.sampleRate(), decoder.channels());
        }
        ++packets;
        packetPts.push_back(sample.presentationTime);
        if (!aac.decode(sample.data.data(), sample.data.size(), theirs)) {
            printf("packet %u: AacDecoder: %s\n", packets, aac.error().c_str());
            ++failures;
        }
        if (!decoder.decode(sample.data.data(), sample.data.size(), sample.presentationTime, frames)) {
            printf("packet %u: AudioDecoder: %s\n", packets, decoder.error().c_str());
            ++failures;
        }
    });
    demuxerPointer = &demuxer;
    for (auto* input : inputs) {
        auto bytes = readFile(input);
        if (bytes.empty() || !demuxer.append(bytes.data(), bytes.size())) {
            printf("%s: %s\n", input, bytes.empty() ? "can't read it" : demuxer.error().c_str());
            return false;
        }
    }
    size_t beforeFlush = frames.size();
    if (!decoder.flush(frames)) {
        printf("flush: %s\n", decoder.error().c_str());
        ++failures;
    }

    unsigned wrongPts = 0;
    unsigned wrongShape = 0;
    for (size_t index = 0; index < frames.size(); ++index) {
        const auto& frame = frames[index];
        if (frame.sampleRate != aac.sampleRate() || frame.channels != aac.channels() || frame.samples != 1024
            || frame.planes.size() != static_cast<size_t>(frame.samples) * frame.channels)
            ++wrongShape;
        if (index < beforeFlush && (index >= packetPts.size() || frame.pts != packetPts[index]))
            ++wrongPts;
        for (uint32_t sample = 0; sample < frame.samples; ++sample) {
            for (uint32_t channel = 0; channel < frame.channels; ++channel)
                ours.push_back(toPcm(frame.channel(channel)[sample]));
        }
    }
    size_t compared = std::min(ours.size(), theirs.size());
    size_t differing = 0;
    for (size_t index = 0; index < compared; ++index)
        differing += ours[index] != theirs[index];
    printf("aac: %u packets, %zu frames (%zu from the flush), %u Hz, %u channels, %zu samples compared, %zu differ, "
        "%u with the wrong PTS, %u the wrong shape, %u failed\n", packets, frames.size(), frames.size() - beforeFlush,
        decoder.sampleRate(), decoder.channels(), compared, differing, wrongPts, wrongShape, failures);
    return packets && !failures && beforeFlush == packets && decoder.sampleRate() == aac.sampleRate()
        && decoder.channels() == aac.channels() && compared == theirs.size() && theirs.size() && !differing && !wrongPts
        && !wrongShape;
}

// A file in memory for avformat, since the engine's FFmpeg has no protocols.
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

bool checkMix(const char* path, int expectedChannels)
{
    Memory memory;
    memory.bytes = readFile(path);
    auto* buffer = static_cast<uint8_t*>(av_malloc(4096));
    AVIOContext* io = avio_alloc_context(buffer, 4096, 0, &memory, readMemory, nullptr, seekMemory);
    AVFormatContext* format = avformat_alloc_context();
    format->pb = io;
    int result = avformat_open_input(&format, nullptr, nullptr, nullptr);
    if (result < 0 || avformat_find_stream_info(format, nullptr) < 0) {
        printf("%s: avformat can't open it\n", path);
        avformat_close_input(&format);
        av_freep(&io->buffer);
        avio_context_free(&io);
        return false;
    }
    int streamIndex = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (streamIndex < 0) {
        printf("%s: no audio stream\n", path);
        avformat_close_input(&format);
        av_freep(&io->buffer);
        avio_context_free(&io);
        return false;
    }
    AVStream* stream = format->streams[streamIndex];
    int sourceChannels = stream->codecpar->ch_layout.nb_channels;
    Media::AudioDecoder decoder;
    if (!decoder.open(stream->codecpar, stream->time_base.num, stream->time_base.den)) {
        printf("can't open the decoder: %s\n", decoder.error().c_str());
        avformat_close_input(&format);
        av_freep(&io->buffer);
        avio_context_free(&io);
        return false;
    }
    std::vector<Media::AudioFrame> frames;
    unsigned failures = 0;
    AVPacket* packet = av_packet_alloc();
    while (av_read_frame(format, packet) >= 0) {
        if (packet->stream_index == streamIndex && !decoder.decode(packet, frames)) {
            printf("packet at %lld: %s\n", static_cast<long long>(packet->pts), decoder.error().c_str());
            ++failures;
        }
        av_packet_unref(packet);
    }
    av_packet_free(&packet);
    if (!decoder.flush(frames)) {
        printf("flush: %s\n", decoder.error().c_str());
        ++failures;
    }
    avformat_close_input(&format);
    av_freep(&io->buffer);
    avio_context_free(&io);

    std::vector<float> left, right;
    unsigned wrongShape = 0;
    unsigned backwards = 0;
    int64_t lastPts = Media::AudioFrame::NoPts;
    float peak = 0;
    for (const auto& frame : frames) {
        if (frame.channels != 2 || frame.sampleRate != 48000)
            ++wrongShape;
        if (frame.pts == Media::AudioFrame::NoPts || (lastPts != Media::AudioFrame::NoPts && frame.pts <= lastPts))
            ++backwards;
        lastPts = frame.pts;
        if (frame.channels != 2)
            continue;
        left.insert(left.end(), frame.channel(0), frame.channel(0) + frame.samples);
        right.insert(right.end(), frame.channel(1), frame.channel(1) + frame.samples);
    }
    for (size_t index = 0; index < left.size(); ++index)
        peak = std::max({ peak, std::fabs(left[index]), std::fabs(right[index]) });
    printf("%s: %d channels in, %zu frames, %u Hz, %u channels, %zu samples a channel, peak %.3f, "
        "%u the wrong shape, %u with a missing or backwards PTS, %u failed\n", path, sourceChannels, frames.size(), decoder.sampleRate(),
        decoder.channels(), left.size(), peak, wrongShape, backwards, failures);
    // A whole number of cycles of every tone, away from the encoder's start and end.
    if (left.size() < 2400 + 19200) {
        printf("too little audio to measure\n");
        return false;
    }
    std::vector<float> leftMiddle(left.begin() + 2400, left.begin() + 2400 + 19200);
    std::vector<float> rightMiddle(right.begin() + 2400, right.begin() + 2400 + 19200);
    struct Tone {
        const char* name;
        double frequency;
        bool inLeft;
        bool inRight;
    };
    const Tone tones[] = { { "FL", 440, true, false }, { "FR", 660, false, true }, { "FC", 880, true, true },
        { "LFE", 110, false, false }, { "SL", 1320, true, false }, { "SR", 1760, false, true } };
    bool ok = sourceChannels == expectedChannels && !failures && !wrongShape && !backwards && peak <= 1.0f && !frames.empty();
    for (const auto& tone : tones) {
        if (expectedChannels == 2 && strcmp(tone.name, "FC") && strcmp(tone.name, "LFE"))
            continue;
        double inLeft = amplitude(leftMiddle, tone.frequency, 48000);
        double inRight = amplitude(rightMiddle, tone.frequency, 48000);
        bool right = (tone.inLeft ? inLeft > 0.02 : inLeft < 0.002) && (tone.inRight ? inRight > 0.02 : inRight < 0.002);
        if (tone.inLeft && tone.inRight)
            right = right && std::fabs(20 * std::log10(inLeft / inRight)) < 0.5;
        printf("  %-3s %4.0f Hz: left %.4f, right %.4f%s\n", tone.name, tone.frequency, inLeft, inRight, right ? "" : " (wrong)");
        ok = ok && right;
    }
    return ok;
}

// One clip from make-audio-clips.py, the channels its decode has to come out with in FFmpeg's
// native order. The same tone follows a channel through every layout: FL 440 Hz, FR 660, FC 880,
// LFE 110, BC 1100, SL 1320, SR 1760, and in 7.1 BL 1540 and BR 1980.
struct ClipSpec {
    const char* file;
    int rate;
    std::vector<int> channels;
    // A channel FFmpeg adds to the layout that the clip leaves silent.
    int silent { AV_CHAN_NONE };
};

double toneFor(int channel, bool sevenOne)
{
    switch (channel) {
    case AV_CHAN_FRONT_LEFT: return 440;
    case AV_CHAN_FRONT_RIGHT: return 660;
    case AV_CHAN_FRONT_CENTER: return 880;
    case AV_CHAN_LOW_FREQUENCY: return 110;
    case AV_CHAN_BACK_CENTER: return 1100;
    case AV_CHAN_SIDE_LEFT: return 1320;
    case AV_CHAN_SIDE_RIGHT: return 1760;
    case AV_CHAN_BACK_LEFT: return sevenOne ? 1540 : 1320;
    case AV_CHAN_BACK_RIGHT: return sevenOne ? 1980 : 1760;
    }
    return 0;
}

const char* channelName(int channel)
{
    switch (channel) {
    case AV_CHAN_FRONT_LEFT: return "FL";
    case AV_CHAN_FRONT_RIGHT: return "FR";
    case AV_CHAN_FRONT_CENTER: return "FC";
    case AV_CHAN_LOW_FREQUENCY: return "LFE";
    case AV_CHAN_BACK_CENTER: return "BC";
    case AV_CHAN_SIDE_LEFT: return "SL";
    case AV_CHAN_SIDE_RIGHT: return "SR";
    case AV_CHAN_BACK_LEFT: return "BL";
    case AV_CHAN_BACK_RIGHT: return "BR";
    }
    return "??";
}

// A clip open in avformat, read from memory.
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

    bool open(const char* path)
    {
        memory.bytes = readFile(path);
        auto* buffer = static_cast<uint8_t*>(av_malloc(4096));
        io = avio_alloc_context(buffer, 4096, 0, &memory, readMemory, nullptr, seekMemory);
        format = avformat_alloc_context();
        format->pb = io;
        if (avformat_open_input(&format, nullptr, nullptr, nullptr) < 0 || avformat_find_stream_info(format, nullptr) < 0)
            return false;
        streamIndex = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
        return streamIndex >= 0;
    }

    AVStream* stream() const { return format->streams[streamIndex]; }
};

// What the decoder hands out before any mixing: a plane a channel, in the layout's own order.
struct Native {
    std::vector<int> channels;
    std::vector<std::vector<float>> planes;
    int rate { 0 };
};

bool decodeNative(const char* path, Native& out)
{
    Input input;
    if (!input.open(path)) {
        printf("%s: avformat can't open it\n", path);
        return false;
    }
    AVCodecParameters* parameters = input.stream()->codecpar;
    const AVCodec* codec = avcodec_find_decoder(parameters->codec_id);
    AVCodecContext* context = codec ? avcodec_alloc_context3(codec) : nullptr;
    if (!context || avcodec_parameters_to_context(context, parameters) < 0 || avcodec_open2(context, codec, nullptr) < 0) {
        printf("%s: can't open the decoder\n", path);
        avcodec_free_context(&context);
        return false;
    }
    AVPacket* packet = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    bool ok = true;
    auto drain = [&] {
        while (true) {
            int result = avcodec_receive_frame(context, frame);
            if (result < 0)
                return result == AVERROR(EAGAIN) || result == AVERROR_EOF;
            if (frame->format != AV_SAMPLE_FMT_FLTP || frame->ch_layout.order != AV_CHANNEL_ORDER_NATIVE) {
                printf("%s: the decoder gave format %d, layout order %d\n", path, frame->format,
                    static_cast<int>(frame->ch_layout.order));
                return false;
            }
            if (out.planes.empty()) {
                out.rate = frame->sample_rate;
                for (int index = 0; index < frame->ch_layout.nb_channels; ++index)
                    out.channels.push_back(av_channel_layout_channel_from_index(&frame->ch_layout, index));
                out.planes.resize(out.channels.size());
            }
            if (static_cast<size_t>(frame->ch_layout.nb_channels) != out.planes.size()) {
                printf("%s: the channel count changed mid-stream\n", path);
                return false;
            }
            for (size_t index = 0; index < out.planes.size(); ++index) {
                auto* data = reinterpret_cast<const float*>(frame->extended_data[index]);
                out.planes[index].insert(out.planes[index].end(), data, data + frame->nb_samples);
            }
        }
    };
    while (ok && av_read_frame(input.format, packet) >= 0) {
        if (packet->stream_index == input.streamIndex)
            ok = avcodec_send_packet(context, packet) >= 0 && drain();
        av_packet_unref(packet);
    }
    if (ok) {
        avcodec_send_packet(context, nullptr);
        ok = drain();
    }
    av_frame_free(&frame);
    av_packet_free(&packet);
    avcodec_free_context(&context);
    return ok && !out.planes.empty();
}

// The window the tones are measured in, 1.0 to 1.4 s: a whole number of cycles of every tone,
// clear of the click at 0.25 s and the encoder's start and end.
std::vector<float> window(const std::vector<float>& samples, int rate)
{
    size_t start = static_cast<size_t>(rate);
    size_t length = static_cast<size_t>(rate * 4 / 10);
    if (samples.size() < start + length)
        return { };
    return std::vector<float>(samples.begin() + start, samples.begin() + start + length);
}

// Where the click sits, the loudest sample between 0.2 and 0.3 s.
long clickAt(const std::vector<float>& samples, int rate)
{
    size_t from = static_cast<size_t>(rate / 5);
    size_t to = std::min(samples.size(), static_cast<size_t>(rate * 3 / 10));
    long best = -1;
    float peak = 0;
    for (size_t index = from; index < to; ++index) {
        if (std::fabs(samples[index]) > peak) {
            peak = std::fabs(samples[index]);
            best = static_cast<long>(index);
        }
    }
    return peak > 0.3f ? best : -1;
}

// Each native plane carries its own channel's tone and none of the others, and the clicks line up.
// swapped puts planes 0 and 1 the wrong way round first, which has to fail.
bool checkClipNative(const std::string& directory, const ClipSpec& spec, bool swapped)
{
    Native native;
    std::string path = directory + "/" + spec.file;
    if (!decodeNative(path.c_str(), native))
        return false;
    if (swapped && native.planes.size() > 1) {
        std::swap(native.planes[0], native.planes[1]);
    }
    bool ok = native.rate == spec.rate && native.channels == spec.channels;
    if (!ok) {
        printf("%s: %d Hz, channels", spec.file, native.rate);
        for (int channel : native.channels)
            printf(" %s", channelName(channel));
        printf(" (wrong)\n");
        return false;
    }
    bool sevenOne = std::count(native.channels.begin(), native.channels.end(), AV_CHAN_SIDE_LEFT)
        && std::count(native.channels.begin(), native.channels.end(), AV_CHAN_BACK_LEFT);
    double seconds = static_cast<double>(native.planes[0].size()) / native.rate;
    if (seconds < 1.9 || seconds > 2.2) {
        printf("%s: %.2f s long (wrong)\n", spec.file, seconds);
        ok = false;
    }
    long firstClick = -1;
    for (size_t plane = 0; plane < native.planes.size(); ++plane) {
        auto middle = window(native.planes[plane], native.rate);
        if (middle.empty()) {
            printf("%s: too little audio to measure\n", spec.file);
            return false;
        }
        for (size_t other = 0; other < native.channels.size(); ++other) {
            double amp = amplitude(middle, toneFor(native.channels[other], sevenOne), native.rate);
            // The encoder keeps about 0.1 of a 0.1 tone. The LFE's low pass takes a little.
            bool right = other == plane && native.channels[plane] != spec.silent ? amp > 0.04 : amp < 0.01;
            if (!right) {
                printf("%s: plane %zu (%s) holds %s's tone at %.4f (wrong)\n", spec.file, plane, channelName(native.channels[plane]),
                    channelName(native.channels[other]), amp);
                ok = false;
            }
        }
        if (native.channels[plane] == AV_CHAN_LOW_FREQUENCY || native.channels[plane] == spec.silent)
            continue;
        long click = clickAt(native.planes[plane], native.rate);
        if (click < 0 || (firstClick >= 0 && std::labs(click - firstClick) > 64)) {
            printf("%s: plane %zu (%s) has its click at %ld, the first was at %ld (skew)\n", spec.file, plane,
                channelName(native.channels[plane]), click, firstClick);
            ok = false;
        }
        if (firstClick < 0)
            firstClick = click;
    }
    printf("%s: %d Hz, %zu channels, %.2f s%s\n", spec.file, native.rate, native.channels.size(), seconds, ok ? "" : " (wrong)");
    return ok;
}

// What AudioDecoder gives the output: one or two channels. A channel counts toward a side by the
// stereo mix, the LFE toward neither.
bool checkClipMix(const std::string& directory, const ClipSpec& spec, std::vector<float>& leftOut, std::vector<float>& rightOut,
    bool checkTones = true)
{
    Input input;
    std::string path = directory + "/" + spec.file;
    if (!input.open(path.c_str())) {
        printf("%s: avformat can't open it\n", spec.file);
        return false;
    }
    AVStream* stream = input.stream();
    Media::AudioDecoder decoder;
    if (!decoder.open(stream->codecpar, stream->time_base.num, stream->time_base.den)) {
        printf("%s: can't open AudioDecoder: %s\n", spec.file, decoder.error().c_str());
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
    size_t expected = std::min<size_t>(spec.channels.size(), 2);
    std::vector<float> left, right;
    for (const auto& frame : frames) {
        if (frame.channels != expected || static_cast<int>(frame.sampleRate) != spec.rate)
            ok = false;
        if (frame.channels != expected)
            continue;
        left.insert(left.end(), frame.channel(0), frame.channel(0) + frame.samples);
        right.insert(right.end(), frame.channel(expected - 1), frame.channel(expected - 1) + frame.samples);
    }
    auto leftMiddle = window(left, spec.rate);
    auto rightMiddle = window(right, spec.rate);
    if (leftMiddle.empty() || rightMiddle.empty()) {
        printf("%s: too little mixed audio to measure\n", spec.file);
        return false;
    }
    bool sevenOne = false;
    for (int channel : spec.channels) {
        if (!checkTones || channel == spec.silent)
            continue;
        double tone = toneFor(channel, sevenOne);
        bool toLeft = channel == AV_CHAN_FRONT_LEFT || channel == AV_CHAN_FRONT_CENTER || channel == AV_CHAN_BACK_CENTER
            || channel == AV_CHAN_SIDE_LEFT || channel == AV_CHAN_BACK_LEFT;
        bool toRight = channel == AV_CHAN_FRONT_RIGHT || channel == AV_CHAN_FRONT_CENTER || channel == AV_CHAN_BACK_CENTER
            || channel == AV_CHAN_SIDE_RIGHT || channel == AV_CHAN_BACK_RIGHT;
        if (expected == 1)
            toLeft = toRight = channel == AV_CHAN_FRONT_CENTER;
        double inLeft = amplitude(leftMiddle, tone, spec.rate);
        double inRight = amplitude(rightMiddle, tone, spec.rate);
        bool right = (toLeft ? inLeft > 0.01 : inLeft < 0.004) && (toRight ? inRight > 0.01 : inRight < 0.004);
        if (!right) {
            printf("%s: %s's tone is %.4f left and %.4f right in the mix (wrong)\n", spec.file, channelName(channel), inLeft, inRight);
            ok = false;
        }
    }
    printf("%s mixed: %zu channels out, %zu samples a channel%s\n", spec.file, expected, left.size(), ok ? "" : " (wrong)");
    leftOut = std::move(leftMiddle);
    rightOut = std::move(rightMiddle);
    return ok;
}

// A clip decoded with the layout kept, mixed the way AX mixes it with the rows for tvMode, into left
// and right. Every channel's tone has to be on the side its name puts it, or on both for the
// center, a back center, the LFE when it goes in, and everything when the TV is mono.
bool checkClipRows(const std::string& directory, const ClipSpec& spec, bool swapped, uint32_t tvMode, bool lfe,
    std::vector<float>& leftOut, std::vector<float>& rightOut, bool checkTones = true)
{
    Input input;
    std::string path = directory + "/" + spec.file;
    if (!input.open(path.c_str())) {
        printf("%s: avformat can't open it\n", spec.file);
        return false;
    }
    AVStream* stream = input.stream();
    Media::AudioDecoder decoder;
    decoder.keepLayout(true);
    if (!decoder.open(stream->codecpar, stream->time_base.num, stream->time_base.den)) {
        printf("%s: can't open AudioDecoder: %s\n", spec.file, decoder.error().c_str());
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
    if (frames.empty()) {
        printf("%s: no frames with the layout kept\n", spec.file);
        return false;
    }
    const Media::Audio::Layout layout = frames.front().layout;
    std::vector<int> names;
    for (size_t index = 0; index < layout.count(); ++index)
        names.push_back(static_cast<int>(layout.channel(index)));
    // Plain stereo and mono come out as they are, which is what 1+1 and 2/0 are.
    if (names != spec.channels) {
        printf("%s: layout kept as %s (wrong)\n", spec.file, layout.names().c_str());
        return false;
    }
    std::vector<std::vector<float>> planes(layout.count());
    for (const auto& frame : frames) {
        if (frame.layout != layout || frame.channels != layout.count()) {
            ok = false;
            continue;
        }
        for (size_t index = 0; index < planes.size(); ++index)
            planes[index].insert(planes[index].end(), frame.channel(static_cast<uint32_t>(index)),
                frame.channel(static_cast<uint32_t>(index)) + frame.samples);
    }
    if (swapped && planes.size() > 1)
        std::swap(planes[0], planes[1]);
    auto rows = layout.rows(tvMode, lfe);
    std::vector<float> left(planes[0].size()), right(planes[0].size());
    for (size_t index = 0; index < planes.size(); ++index) {
        if (rows[index].drc[0] != rows[index].tv[0] || rows[index].drc[1] != rows[index].tv[1])
            ok = false;
        for (size_t sample = 0; sample < left.size(); ++sample) {
            left[sample] += planes[index][sample] * rows[index].tv[0];
            right[sample] += planes[index][sample] * rows[index].tv[1];
        }
    }
    auto leftMiddle = window(left, spec.rate);
    auto rightMiddle = window(right, spec.rate);
    if (leftMiddle.empty() || rightMiddle.empty()) {
        printf("%s: too little audio through the rows to measure\n", spec.file);
        return false;
    }
    for (int channel : spec.channels) {
        if (!checkTones || channel == spec.silent)
            continue;
        double tone = toneFor(channel, false);
        bool center = channel == AV_CHAN_FRONT_CENTER || channel == AV_CHAN_BACK_CENTER || (lfe && channel == AV_CHAN_LOW_FREQUENCY);
        bool toLeft = center || channel == AV_CHAN_FRONT_LEFT || channel == AV_CHAN_SIDE_LEFT || channel == AV_CHAN_BACK_LEFT;
        bool toRight = center || channel == AV_CHAN_FRONT_RIGHT || channel == AV_CHAN_SIDE_RIGHT || channel == AV_CHAN_BACK_RIGHT;
        if (tvMode == Media::Audio::TvMono)
            toLeft = toRight = toLeft || toRight;
        double inLeft = amplitude(leftMiddle, tone, spec.rate);
        double inRight = amplitude(rightMiddle, tone, spec.rate);
        bool right = (toLeft ? inLeft > 0.01 : inLeft < 0.004) && (toRight ? inRight > 0.01 : inRight < 0.004);
        if (toLeft && toRight && std::fabs(inLeft - inRight) > 0.005)
            right = false;
        if (!right) {
            printf("%s: %s's tone is %.4f left and %.4f right through the %s rows (wrong)\n", spec.file, channelName(channel), inLeft,
                inRight, Media::Audio::tvModeName(tvMode));
            ok = false;
        }
    }
    // AC-3 names its own center and surround levels once there's a center or a surround to fold.
    bool fromStream = layout.levels().fromStream;
    bool folds = spec.channels.size() > 2
        && std::any_of(spec.channels.begin(), spec.channels.end(), [](int channel) {
               return channel == AV_CHAN_FRONT_CENTER || channel == AV_CHAN_BACK_CENTER || channel == AV_CHAN_SIDE_LEFT;
           });
    if (folds && std::string(spec.file).find("ac3") != std::string::npos && !fromStream) {
        printf("%s: the stream's downmix levels weren't read (wrong)\n", spec.file);
        ok = false;
    }
    printf("%s rows (%s%s): %s, center %.3f surround %.3f from the %s%s\n", spec.file, Media::Audio::tvModeName(tvMode), lfe ? ", LFE in" : "",
        layout.names().c_str(), layout.levels().center, layout.levels().surround, fromStream ? "stream" : "standard", ok ? "" : " (wrong)");
    leftOut = std::move(leftMiddle);
    rightOut = std::move(rightMiddle);
    return ok;
}

// Through the rows 1/0 and 1/0+LFE come out at the same level, the center at 0.707 of its 0.25 on
// each side.
bool checkRowLevels(const std::string& directory)
{
    std::vector<float> monoLeft, monoRight, lfeLeft, lfeRight;
    if (!checkClipRows(directory, { "level-1-0.ac3", 48000, { AV_CHAN_FRONT_CENTER } }, false, Media::Audio::TvStereo, false, monoLeft,
            monoRight, false)
        || !checkClipRows(directory, { "level-1-0-lfe.ac3", 48000, { AV_CHAN_FRONT_CENTER, AV_CHAN_LOW_FREQUENCY } }, false,
            Media::Audio::TvStereo, false, lfeLeft, lfeRight, false))
        return false;
    double mono = amplitude(monoLeft, 1000, 48000), monoR = amplitude(monoRight, 1000, 48000);
    double withLfe = amplitude(lfeLeft, 1000, 48000), withLfeR = amplitude(lfeRight, 1000, 48000);
    bool ok = std::fabs(mono - 0.25 * 0.7071) < 0.015 && std::fabs(mono - monoR) < 0.003 && std::fabs(withLfe - withLfeR) < 0.003
        && std::fabs(withLfe / mono - 1) < 0.03;
    printf("row levels: 1/0 %.4f, 1/0+LFE %.4f, ratio %.3f (%.2f dB)%s\n", mono, withLfe, withLfe / mono, 20 * std::log10(withLfe / mono),
        ok ? "" : " (wrong)");
    return ok;
}

// The clips the layout check runs. AC-3 names the surrounds SL and SR in 2/2 and 3/2.
std::vector<ClipSpec> clipSpecs()
{
    const int FL = AV_CHAN_FRONT_LEFT, FR = AV_CHAN_FRONT_RIGHT, FC = AV_CHAN_FRONT_CENTER, LFE = AV_CHAN_LOW_FREQUENCY;
    const int BC = AV_CHAN_BACK_CENTER, SL = AV_CHAN_SIDE_LEFT, SR = AV_CHAN_SIDE_RIGHT;
    const int BL = AV_CHAN_BACK_LEFT, BR = AV_CHAN_BACK_RIGHT;
    return {
        { "ac3-1plus1.ac3", 48000, { FL, FR } },
        { "ac3-1-0.ac3", 48000, { FC } },
        { "ac3-1-0-lfe.ac3", 48000, { FC, LFE } },
        { "ac3-2-0.ac3", 48000, { FL, FR } },
        { "ac3-2-0-lfe.ac3", 48000, { FL, FR, LFE } },
        { "ac3-3-0.ac3", 48000, { FL, FR, FC } },
        { "ac3-3-0-lfe.ac3", 48000, { FL, FR, FC, LFE } },
        { "ac3-2-1.ac3", 48000, { FL, FR, BC } },
        { "ac3-2-1-lfe.ac3", 48000, { FL, FR, LFE, BC } },
        { "ac3-3-1.ac3", 48000, { FL, FR, FC, BC } },
        { "ac3-3-1-lfe.ac3", 48000, { FL, FR, FC, LFE, BC } },
        { "ac3-2-2.ac3", 48000, { FL, FR, SL, SR } },
        { "ac3-2-2-lfe.ac3", 48000, { FL, FR, FC, LFE, SL, SR }, FC },
        { "ac3-3-2.ac3", 48000, { FL, FR, FC, SL, SR } },
        { "ac3-3-2-lfe.ac3", 48000, { FL, FR, FC, LFE, SL, SR } },
        { "eac3-3-2-lfe.eac3", 48000, { FL, FR, FC, LFE, SL, SR } },
        { "aac-7-1.m4a", 48000, { FL, FR, FC, LFE, BL, BR, SL, SR } },
    };
}

// A 1/0 clip and a 1/0+LFE clip with the same 1 kHz center tone at 0.25. 1/0 comes out mono and
// stays at 0.25. 1/0+LFE is two channels that get mixed down, so each side holds the center at
// 0.707 of that. Output puts a mono voice on both sides at full scale, which leaves 1/0 3 dB
// louder than 1/0+LFE.
bool checkLevels(const std::string& directory)
{
    std::vector<float> monoLeft, monoRight, lfeLeft, lfeRight;
    if (!checkClipMix(directory, { "level-1-0.ac3", 48000, { AV_CHAN_FRONT_CENTER } }, monoLeft, monoRight, false)
        || !checkClipMix(directory, { "level-1-0-lfe.ac3", 48000, { AV_CHAN_FRONT_CENTER, AV_CHAN_LOW_FREQUENCY } }, lfeLeft, lfeRight, false))
        return false;
    double mono = amplitude(monoLeft, 1000, 48000);
    double left = amplitude(lfeLeft, 1000, 48000);
    double right = amplitude(lfeRight, 1000, 48000);
    double ratio = left / mono;
    bool ok = std::fabs(mono - 0.25) < 0.02 && std::fabs(left - right) < 0.005 && std::fabs(ratio - 0.7071) < 0.03;
    printf("levels: 1/0 %.4f, 1/0+LFE %.4f left and %.4f right, ratio %.3f (%.1f dB)%s\n", mono, left, right, ratio,
        20 * std::log10(ratio), ok ? "" : " (wrong)");
    return ok;
}

// 44.1 kHz stays 44.1 kHz, and the 1 kHz tone comes out at 1 kHz and 0.25 in both channels.
bool check44100(const std::string& directory)
{
    std::vector<float> left, right;
    if (!checkClipMix(directory, { "tone-44100-1k.m4a", 44100, { AV_CHAN_FRONT_LEFT, AV_CHAN_FRONT_RIGHT } }, left, right, false))
        return false;
    double inLeft = amplitude(left, 1000, 44100), inRight = amplitude(right, 1000, 44100);
    double off = amplitude(left, 1100, 44100);
    bool ok = std::fabs(inLeft - 0.25) < 0.02 && std::fabs(inRight - 0.25) < 0.02 && off < 0.01;
    printf("44.1 kHz tone: %.4f left, %.4f right, %.4f at 1100 Hz%s\n", inLeft, inRight, off, ok ? "" : " (wrong)");
    Native sweep;
    std::string path = directory + "/sweep-44100.m4a";
    if (!decodeNative(path.c_str(), sweep) || sweep.rate != 44100 || sweep.planes.size() != 2) {
        printf("sweep-44100.m4a: wrong rate or channels\n");
        return false;
    }
    // The chirp is 200 Hz plus 900 Hz a second, so a 45 ms slice at 0.2 s sits near 380 Hz and one at
    // 1.8 s near 1820.
    auto band = [&](double at, double low, double high) {
        size_t from = static_cast<size_t>(at * 44100);
        std::vector<float> part(sweep.planes[0].begin() + from, sweep.planes[0].begin() + from + 2000);
        double best = 0;
        for (double frequency = low; frequency <= high; frequency += 5)
            best = std::max(best, amplitude(part, frequency, 44100));
        return best;
    };
    double early = band(0.2, 340, 420), late = band(1.8, 1780, 1860);
    double wrongEarly = band(0.2, 1780, 1860);
    bool sweepOk = early > 0.1 && late > 0.1 && wrongEarly < 0.03;
    printf("44.1 kHz sweep: %.3f near 380 Hz at 0.2 s, %.3f near 1820 Hz at 1.8 s, %.3f of 1820 Hz at 0.2 s%s\n", early, late, wrongEarly,
        sweepOk ? "" : " (wrong)");
    return ok && sweepOk;
}

bool checkClips(const std::string& directory, bool swapped)
{
    bool ok = true;
    for (const auto& spec : clipSpecs()) {
        ok = checkClipNative(directory, spec, swapped) && ok;
        if (strcmp(spec.file, "aac-7-1.m4a")) {
            std::vector<float> left, right;
            ok = checkClipMix(directory, spec, left, right) && ok;
            ok = checkClipRows(directory, spec, swapped, Media::Audio::TvStereo, false, left, right) && ok;
            if (!swapped && spec.channels.size() > 2) {
                ok = checkClipRows(directory, spec, false, Media::Audio::TvMono, false, left, right) && ok;
                if (std::count(spec.channels.begin(), spec.channels.end(), AV_CHAN_LOW_FREQUENCY))
                    ok = checkClipRows(directory, spec, false, Media::Audio::TvStereo, true, left, right) && ok;
            }
        }
    }
    if (!swapped)
        ok = checkLevels(directory) && checkRowLevels(directory) && check44100(directory) && ok;
    return ok;
}

} // namespace

int main(int argc, char** argv)
{
    const char* fiveOne = nullptr;
    const char* centerLfe = nullptr;
    const char* clips = nullptr;
    bool swapped = false;
    std::vector<const char*> inputs;
    for (int index = 1; index < argc; ++index) {
        if (!strcmp(argv[index], "--five-one") && index + 1 < argc)
            fiveOne = argv[++index];
        else if (!strcmp(argv[index], "--center-lfe") && index + 1 < argc)
            centerLfe = argv[++index];
        else if (!strcmp(argv[index], "--clips") && index + 1 < argc)
            clips = argv[++index];
        else if (!strcmp(argv[index], "--swap-channels"))
            swapped = true;
        else
            inputs.push_back(argv[index]);
    }
    if (clips) {
        bool clipsOk = checkClips(clips, swapped);
        printf(clipsOk ? "ok\n" : "FAILED\n");
        return clipsOk ? 0 : 1;
    }
    if (!fiveOne || inputs.size() < 2) {
        fprintf(stderr, "usage: audio-decode-test --five-one FILE [--center-lfe FILE] init.mp4 segment...\n");
        return 2;
    }
    bool aacOk = checkAac(inputs);
    bool fiveOneOk = checkMix(fiveOne, 6);
    bool centerLfeOk = !centerLfe || checkMix(centerLfe, 2);
    bool ok = aacOk && fiveOneOk && centerLfeOk;
    printf(ok ? "ok\n" : "FAILED\n");
    return ok ? 0 : 1;
}
