// The decoder in AudioDecoder.h, and the decoder lookup SupportAnswer.h asks.

#include "AudioDecoder.h"
#include "SupportAnswer.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libavutil/downmix_info.h>
#include <libavutil/error.h>
#include <libavutil/frame.h>
#include <libavutil/mem.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
}

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace Media {

AudioDecoder::~AudioDecoder()
{
    swr_free(&m_resampler);
    av_frame_free(&m_frame);
    av_packet_free(&m_packet);
    avcodec_free_context(&m_context);
}

bool AudioDecoder::fail(const char* what, int code)
{
    char text[AV_ERROR_MAX_STRING_SIZE] = { };
    av_strerror(code, text, sizeof(text));
    m_error = std::string(what) + ": " + text;
    return false;
}

bool AudioDecoder::open(const AVCodecParameters* parameters, int timeBaseNum, int timeBaseDen)
{
    if (m_context) {
        m_error = "the decoder is already open";
        return false;
    }
    const AVCodec* codec = avcodec_find_decoder(parameters->codec_id);
    if (!codec || codec->type != AVMEDIA_TYPE_AUDIO) {
        m_error = std::string("this FFmpeg has no audio decoder for ") + avcodec_get_name(parameters->codec_id);
        return false;
    }
    m_context = avcodec_alloc_context3(codec);
    if (!m_context) {
        m_error = "no memory for the decoder";
        return false;
    }
    int result = avcodec_parameters_to_context(m_context, parameters);
    if (result < 0)
        return fail("avcodec_parameters_to_context", result);
    if (timeBaseNum > 0 && timeBaseDen > 0)
        m_context->pkt_timebase = AVRational { timeBaseNum, timeBaseDen };
    return start(codec);
}

bool AudioDecoder::open(int codecId, const std::vector<uint8_t>& extradata, uint32_t sampleRate, uint32_t channels)
{
    if (m_context) {
        m_error = "the decoder is already open";
        return false;
    }
    auto id = static_cast<AVCodecID>(codecId);
    const AVCodec* codec = avcodec_find_decoder(id);
    if (!codec || codec->type != AVMEDIA_TYPE_AUDIO) {
        m_error = std::string("this FFmpeg has no audio decoder for ") + avcodec_get_name(id);
        return false;
    }
    m_context = avcodec_alloc_context3(codec);
    if (!m_context) {
        m_error = "no memory for the decoder";
        return false;
    }
    if (!extradata.empty()) {
        // FFmpeg reads a little past the end of extradata.
        m_context->extradata = static_cast<uint8_t*>(av_mallocz(extradata.size() + AV_INPUT_BUFFER_PADDING_SIZE));
        if (!m_context->extradata) {
            m_error = "no memory for the decoder";
            return false;
        }
        std::memcpy(m_context->extradata, extradata.data(), extradata.size());
        m_context->extradata_size = static_cast<int>(extradata.size());
    }
    m_context->sample_rate = static_cast<int>(sampleRate);
    if (channels)
        av_channel_layout_default(&m_context->ch_layout, static_cast<int>(channels));
    return start(codec);
}

static AVCodecID codecId(AudioCodec codec)
{
    if (codec == AudioCodec::Mp3)
        return AV_CODEC_ID_MP3;
    if (codec == AudioCodec::Ac3)
        return AV_CODEC_ID_AC3;
    if (codec == AudioCodec::Eac3)
        return AV_CODEC_ID_EAC3;
    if (codec == AudioCodec::Opus)
        return AV_CODEC_ID_OPUS;
    if (codec == AudioCodec::Flac)
        return AV_CODEC_ID_FLAC;
    if (codec == AudioCodec::Vorbis)
        return AV_CODEC_ID_VORBIS;
    return AV_CODEC_ID_AAC;
}

bool AudioDecoder::open(AudioCodec codec, const std::vector<uint8_t>& extradata, uint32_t sampleRate, uint32_t channels)
{
    return open(static_cast<int>(codecId(codec)), extradata, sampleRate, channels);
}

bool hasDecoder(AudioCodec codec)
{
    if ((codec == AudioCodec::Opus || codec == AudioCodec::Flac || codec == AudioCodec::Vorbis) && !audioFormatsOn())
        return false;
    const AVCodec* decoder = avcodec_find_decoder(codecId(codec));
    return decoder && decoder->type == AVMEDIA_TYPE_AUDIO;
}

bool hasDecoder(VideoCodec codec)
{
    // PLAYER_MPEG2=0 leaves MPEG-2 out of the answers and the players.
    const char* off = codec == VideoCodec::Mpeg2 ? getenv("PLAYER_MPEG2") : nullptr;
    if (off && atoi(off) <= 0)
        return false;
    const AVCodec* decoder = avcodec_find_decoder(codec == VideoCodec::Mpeg2 ? AV_CODEC_ID_MPEG2VIDEO : AV_CODEC_ID_NONE);
    return decoder && decoder->type == AVMEDIA_TYPE_VIDEO;
}

bool AudioDecoder::start(const AVCodec* codec)
{
    m_packet = av_packet_alloc();
    m_frame = av_frame_alloc();
    if (!m_packet || !m_frame) {
        m_error = "no memory for the decoder";
        return false;
    }
    m_ac3 = codec->id == AV_CODEC_ID_AC3 || codec->id == AV_CODEC_ID_EAC3;
    if (m_loud && m_ac3 && m_context->priv_data) {
        // Light is FFmpeg's own default, the stream's dynrng at full scale.
        av_opt_set_double(m_context->priv_data, "drc_scale", m_loudness.drc == Audio::Drc::Off ? 0.0 : 1.0, 0);
        av_opt_set_int(m_context->priv_data, "heavy_compr", m_loudness.drc == Audio::Drc::Heavy ? 1 : 0, 0);
    }
    int result = avcodec_open2(m_context, codec, nullptr);
    if (result < 0)
        return fail("avcodec_open2", result);
    m_lfeMix = Audio::lfeMixFromEnvironment();
    m_sampleRate = m_context->sample_rate;
    m_channels = std::min(m_context->ch_layout.nb_channels, m_keepLayout ? static_cast<int>(Audio::Layout::kMaxChannels) : 2);
    return true;
}

bool AudioDecoder::decode(const AVPacket* packet, std::vector<AudioFrame>& frames)
{
    if (!m_context) {
        m_error = "the decoder isn't open";
        return false;
    }
    if (!packet || !packet->size) {
        m_error = "an empty packet";
        return false;
    }
    if ((m_loud || m_padFold) && m_ac3) {
        if (int dialnorm = Audio::dialnormOf(packet->data, static_cast<size_t>(packet->size)))
            m_dialnorm = dialnorm;
    }
    return send(packet, frames);
}

bool AudioDecoder::decode(const uint8_t* data, size_t size, int64_t pts, std::vector<AudioFrame>& frames, uint32_t skipStart,
    uint32_t skipEnd)
{
    if (!m_context) {
        m_error = "the decoder isn't open";
        return false;
    }
    if (!size) {
        m_error = "an empty packet";
        return false;
    }
    if ((m_loud || m_padFold) && m_ac3) {
        if (int dialnorm = Audio::dialnormOf(data, size))
            m_dialnorm = dialnorm;
    }
    // A packet of its own, since FFmpeg reads a little past the end of one too.
    int result = av_new_packet(m_packet, static_cast<int>(size));
    if (result < 0)
        return fail("av_new_packet", result);
    std::memcpy(m_packet->data, data, size);
    m_packet->pts = pts == AudioFrame::NoPts ? AV_NOPTS_VALUE : pts;
    // FFmpeg drops them itself when the packet names them, little-endian, the way avformat does.
    if (skipStart || skipEnd) {
        uint8_t* skip = av_packet_new_side_data(m_packet, AV_PKT_DATA_SKIP_SAMPLES, 10);
        if (!skip) {
            av_packet_unref(m_packet);
            return fail("av_packet_new_side_data", AVERROR(ENOMEM));
        }
        for (int byte = 0; byte < 4; ++byte) {
            skip[byte] = static_cast<uint8_t>(skipStart >> (8 * byte));
            skip[4 + byte] = static_cast<uint8_t>(skipEnd >> (8 * byte));
        }
        skip[8] = skip[9] = 0;
    }
    bool sent = send(m_packet, frames);
    av_packet_unref(m_packet);
    return sent;
}

bool AudioDecoder::flush(std::vector<AudioFrame>& frames)
{
    if (!m_context) {
        m_error = "the decoder isn't open";
        return false;
    }
    bool drained = send(nullptr, frames);
    avcodec_flush_buffers(m_context);
    return drained;
}

bool AudioDecoder::send(const AVPacket* packet, std::vector<AudioFrame>& frames)
{
    int result = avcodec_send_packet(m_context, packet);
    if (result < 0 && result != AVERROR_EOF)
        return fail("avcodec_send_packet", result);
    while ((result = avcodec_receive_frame(m_context, m_frame)) >= 0) {
        bool converted = convert(frames);
        av_frame_unref(m_frame);
        if (!converted)
            return false;
    }
    if (result != AVERROR(EAGAIN) && result != AVERROR_EOF)
        return fail("avcodec_receive_frame", result);
    return true;
}

namespace {

static_assert(static_cast<int>(Audio::Channel::FrontLeft) == AV_CHAN_FRONT_LEFT && static_cast<int>(Audio::Channel::FrontRight) == AV_CHAN_FRONT_RIGHT
    && static_cast<int>(Audio::Channel::FrontCenter) == AV_CHAN_FRONT_CENTER && static_cast<int>(Audio::Channel::LowFrequency) == AV_CHAN_LOW_FREQUENCY
    && static_cast<int>(Audio::Channel::BackLeft) == AV_CHAN_BACK_LEFT && static_cast<int>(Audio::Channel::BackRight) == AV_CHAN_BACK_RIGHT
    && static_cast<int>(Audio::Channel::BackCenter) == AV_CHAN_BACK_CENTER && static_cast<int>(Audio::Channel::SideLeft) == AV_CHAN_SIDE_LEFT
    && static_cast<int>(Audio::Channel::SideRight) == AV_CHAN_SIDE_RIGHT, "Audio::Channel is FFmpeg's numbering");

Audio::Channel channelOf(AVChannel channel)
{
    switch (channel) {
    case AV_CHAN_FRONT_LEFT:
    case AV_CHAN_FRONT_RIGHT:
    case AV_CHAN_FRONT_CENTER:
    case AV_CHAN_LOW_FREQUENCY:
    case AV_CHAN_BACK_LEFT:
    case AV_CHAN_BACK_RIGHT:
    case AV_CHAN_BACK_CENTER:
    case AV_CHAN_SIDE_LEFT:
    case AV_CHAN_SIDE_RIGHT:
        return static_cast<Audio::Channel>(channel);
    default:
        return Audio::Channel::Unknown;
    }
}

// A level from the stream, when it's one a fold can use.
bool usable(double level)
{
    return level >= 0 && level <= 4;
}

// The frame's channels in plane order, and the downmix levels the decoder read from the stream.
Audio::Layout layoutOf(const AVFrame* frame)
{
    const AVChannelLayout& layout = frame->ch_layout;
    if (layout.order == AV_CHANNEL_ORDER_UNSPEC) {
        if (layout.nb_channels <= 2)
            return Audio::Layout::standard(static_cast<unsigned>(layout.nb_channels));
        return Audio::Layout(std::vector<Audio::Channel>(layout.nb_channels, Audio::Channel::Unknown));
    }
    std::vector<Audio::Channel> channels;
    for (int index = 0; index < layout.nb_channels; ++index)
        channels.push_back(channelOf(av_channel_layout_channel_from_index(&layout, static_cast<unsigned>(index))));
    Audio::Levels levels;
    if (const AVFrameSideData* side = av_frame_get_side_data(frame, AV_FRAME_DATA_DOWNMIX_INFO)) {
        const auto* info = reinterpret_cast<const AVDownmixInfo*>(side->data);
        if (usable(info->center_mix_level) && usable(info->surround_mix_level)) {
            levels.center = static_cast<float>(info->center_mix_level);
            levels.surround = static_cast<float>(info->surround_mix_level);
            levels.fromStream = true;
        }
        // A stream that sets no LFE level leaves it at 0, and the LFE keeps -3 dB when it goes in.
        if (info->lfe_mix_level > 0 && usable(info->lfe_mix_level))
            levels.lfe = static_cast<float>(info->lfe_mix_level);
    }
    return Audio::Layout(std::move(channels), levels);
}

} // namespace

bool AudioDecoder::resample(bool stereo, int& samples)
{
    int channels = m_frame->ch_layout.nb_channels;
    int rate = m_frame->sample_rate;
    uint64_t layout = m_frame->ch_layout.order == AV_CHANNEL_ORDER_NATIVE ? m_frame->ch_layout.u.mask : 0;
    if (!m_resampler || m_resamplerFormat != m_frame->format || m_resamplerRate != rate || m_resamplerLayout != layout
        || m_resamplerChannels != channels || m_resamplerStereo != stereo) {
        swr_free(&m_resampler);
        AVChannelLayout in { };
        AVChannelLayout out { };
        // swresample can't mix channels it has no names for, so those get the usual layout
        // for their count.
        if (m_frame->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC)
            av_channel_layout_default(&in, channels);
        else
            av_channel_layout_copy(&in, &m_frame->ch_layout);
        if (stereo)
            out = AV_CHANNEL_LAYOUT_STEREO;
        else
            av_channel_layout_copy(&out, &in);
        int result = swr_alloc_set_opts2(&m_resampler, &out, AV_SAMPLE_FMT_FLTP, rate, &in,
            static_cast<AVSampleFormat>(m_frame->format), rate, 0, nullptr);
        av_channel_layout_uninit(&in);
        av_channel_layout_uninit(&out);
        if (result < 0)
            return fail("swr_alloc_set_opts2", result);
        // Keeps the downmix within full scale, which swresample only does on its own for
        // integer output.
        av_opt_set_double(m_resampler, "rematrix_maxval", 1.0, 0);
        result = swr_init(m_resampler);
        if (result < 0) {
            swr_free(&m_resampler);
            return fail("swr_init", result);
        }
        m_resamplerFormat = m_frame->format;
        m_resamplerRate = rate;
        m_resamplerLayout = layout;
        m_resamplerChannels = channels;
        m_resamplerStereo = stereo;
    }
    int outChannels = stereo ? 2 : channels;
    int capacity = swr_get_out_samples(m_resampler, m_frame->nb_samples);
    if (capacity < 0)
        return fail("swr_get_out_samples", capacity);
    m_converted.resize(static_cast<size_t>(capacity) * outChannels);
    uint8_t* planes[AV_NUM_DATA_POINTERS] = { };
    if (outChannels > AV_NUM_DATA_POINTERS) {
        m_error = "too many channels to convert";
        return false;
    }
    for (int channel = 0; channel < outChannels; ++channel)
        planes[channel] = reinterpret_cast<uint8_t*>(m_converted.data() + static_cast<size_t>(channel) * capacity);
    int converted = swr_convert(m_resampler, planes, capacity, const_cast<const uint8_t**>(m_frame->extended_data), m_frame->nb_samples);
    if (converted < 0)
        return fail("swr_convert", converted);
    // The rate stays the same, so all of it comes out at once and capacity is only an upper bound.
    for (int channel = 1; channel < outChannels && converted < capacity; ++channel)
        std::memmove(m_converted.data() + static_cast<size_t>(channel) * converted,
            m_converted.data() + static_cast<size_t>(channel) * capacity, sizeof(float) * converted);
    m_converted.resize(static_cast<size_t>(converted) * outChannels);
    samples = converted;
    return true;
}

bool AudioDecoder::convert(std::vector<AudioFrame>& frames)
{
    int channels = m_frame->ch_layout.nb_channels;
    int samples = m_frame->nb_samples;
    int rate = m_frame->sample_rate;
    if (channels <= 0 || samples <= 0 || rate <= 0) {
        m_error = "the decoder gave a frame with no channels, samples or rate";
        return false;
    }
    AudioFrame frame;
    frame.sampleRate = static_cast<uint32_t>(rate);
    frame.pts = m_frame->pts == AV_NOPTS_VALUE ? AudioFrame::NoPts : m_frame->pts;

    // Mono and stereo go out as they are. Two channels that aren't left and right, like AC-3's
    // center and LFE, go through the rows like 5.1, and so does everything up to 5.1. Past that
    // swresample makes stereo.
    uint64_t mask = m_frame->ch_layout.order == AV_CHANNEL_ORDER_NATIVE ? m_frame->ch_layout.u.mask : 0;
    bool plain = channels == 1 || (channels == 2 && (!mask || mask == AV_CH_LAYOUT_STEREO));
    Audio::Layout source = plain ? Audio::Layout::standard(static_cast<unsigned>(channels)) : layoutOf(m_frame);
    bool rows = plain || source.supported();
    // Planar float in the frame's own layout, or stereo from swresample.
    std::vector<const float*> planes;
    int planeSamples = samples;
    if (m_frame->format == AV_SAMPLE_FMT_FLTP && rows) {
        for (int channel = 0; channel < channels; ++channel)
            planes.push_back(reinterpret_cast<const float*>(m_frame->extended_data[channel]));
    } else {
        if (!resample(!rows, planeSamples))
            return false;
        int outChannels = rows ? channels : 2;
        for (int channel = 0; channel < outChannels; ++channel)
            planes.push_back(m_converted.data() + static_cast<size_t>(channel) * planeSamples);
        if (!rows)
            source = Audio::Layout::standard(2);
    }
    frame.samples = static_cast<uint32_t>(planeSamples);
    // Left and right with or without an LFE that stays out is stereo already and keeps its level.
    bool mixes = false;
    for (size_t index = 0; index < source.count(); ++index) {
        auto channel = source.channel(index);
        mixes = mixes || (channel != Audio::Channel::FrontLeft && channel != Audio::Channel::FrontRight
            && (channel != Audio::Channel::LowFrequency || m_lfeMix));
    }
    m_folded = m_keepLayout && (m_loud || m_padFold) && m_loudness.on && !plain && rows && mixes;
    m_padFolded = m_folded && !m_loud;
    if (m_padFolded) {
        // The stream's channels as they are, then the GamePad's fold of them.
        size_t count = planes.size();
        frame.layout = source.withGamePadFold().withBus({ 1, Audio::busFor(m_loudness.gamepadTrimDb).gamepad });
        frame.channels = static_cast<uint32_t>(count + 2);
        frame.planes.resize(static_cast<size_t>(planeSamples) * (count + 2));
        for (size_t channel = 0; channel < count; ++channel)
            std::memcpy(frame.planes.data() + channel * planeSamples, planes[channel], sizeof(float) * planeSamples);
        float* left = frame.planes.data() + count * planeSamples;
        float* right = left + planeSamples;
        source.fold(planes.data(), static_cast<size_t>(planeSamples), left, right, m_lfeMix);
        m_makeup = Audio::makeupFor(source.stereo(m_lfeMix));
        float gain = m_makeup * Audio::fromDb(Audio::dialnormGainDb(m_dialnorm, m_loudness.dialogTarget));
        for (size_t sample = 0; sample < static_cast<size_t>(planeSamples) * 2; ++sample)
            left[sample] *= gain;
        m_limiter.process(left, right, static_cast<size_t>(planeSamples), frame.sampleRate);
        m_foldSource = source;
    } else if (m_folded) {
        frame.channels = 2;
        frame.planes.resize(static_cast<size_t>(planeSamples) * 2);
        float* left = frame.planes.data();
        float* right = left + planeSamples;
        source.fold(planes.data(), static_cast<size_t>(planeSamples), left, right, m_lfeMix);
        m_makeup = Audio::makeupFor(source.stereo(m_lfeMix));
        float gain = m_makeup * Audio::fromDb(Audio::dialnormGainDb(m_dialnorm, m_loudness.dialogTarget));
        for (size_t sample = 0; sample < frame.planes.size(); ++sample)
            frame.planes[sample] *= gain;
        m_limiter.process(left, right, static_cast<size_t>(planeSamples), frame.sampleRate);
        frame.layout = Audio::Layout::standard(2).withBus(Audio::busFor(m_loudness.gamepadTrimDb));
        m_foldSource = source;
    } else if (plain || !rows || m_keepLayout) {
        frame.layout = source;
        frame.channels = static_cast<uint32_t>(planes.size());
        frame.planes.resize(static_cast<size_t>(planeSamples) * planes.size());
        for (size_t channel = 0; channel < planes.size(); ++channel)
            std::memcpy(frame.planes.data() + channel * planeSamples, planes[channel], sizeof(float) * planeSamples);
    } else {
        frame.layout = Audio::Layout::standard(2);
        frame.channels = 2;
        frame.planes.resize(static_cast<size_t>(planeSamples) * 2);
        source.fold(planes.data(), static_cast<size_t>(planeSamples), frame.planes.data(), frame.planes.data() + planeSamples,
            m_lfeMix);
    }
    m_sampleRate = frame.sampleRate;
    m_channels = frame.channels;
    m_layout = frame.layout;
    if (frame.samples)
        frames.push_back(std::move(frame));
    return true;
}

std::string AudioDecoder::foldNote() const
{
    if (!m_folded)
        return "no fold";
    std::string text = (m_padFolded ? "GamePad's own fold of " : "fold ") + m_foldSource.names() + " to stereo,";
    auto gains = m_foldSource.stereo(m_lfeMix);
    char part[96];
    for (size_t index = 0; index < gains.size(); ++index) {
        snprintf(part, sizeof(part), " %s %.3f/%.3f", Audio::channelName(m_foldSource.channel(index)), gains[index][0], gains[index][1]);
        text += part;
    }
    float dialnormDb = Audio::dialnormGainDb(m_dialnorm, m_loudness.dialogTarget);
    auto bus = Audio::busFor(m_loudness.gamepadTrimDb);
    snprintf(part, sizeof(part), ", makeup %+.2f dB", 20 * std::log10(m_makeup));
    text += part;
    if (!m_ac3)
        text += ", no dialnorm";
    else if (!m_dialnorm)
        text += ", no dialnorm read yet";
    else if (m_dialnorm <= -31)
        text += ", dialnorm -31 (unmeasured), no gain";
    else if (!m_loudness.dialogTarget)
        text += ", dialnorm off";
    else {
        snprintf(part, sizeof(part), ", dialnorm %d to %.0f %+.1f dB", m_dialnorm, m_loudness.dialogTarget, dialnormDb);
        text += part;
    }
    if (m_padFolded) {
        snprintf(part, sizeof(part), ", DRC %s, GamePad %.3f, the TV's channels untouched, limiter at %.1f dBFS",
            m_ac3 ? "as the TV gets it" : "none", bus.gamepad, 20 * std::log10(Audio::Limiter::kCeiling));
        return text + part;
    }
    snprintf(part, sizeof(part), ", DRC %s, GamePad trim %+.1f dB (TV %.3f GamePad %.3f), limiter at %.1f dBFS",
        m_ac3 ? Audio::drcName(m_loudness.drc) : "none", m_loudness.gamepadTrimDb, bus.tv, bus.gamepad,
        20 * std::log10(Audio::Limiter::kCeiling));
    return text + part;
}

} // namespace Media
