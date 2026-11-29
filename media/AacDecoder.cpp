// The decoder in AacDecoder.h.

#include "AacDecoder.h"

#include "PcmConvert.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/frame.h>
#include <libavutil/mem.h>
}

#include <cstring>

namespace Media {

AacDecoder::~AacDecoder()
{
    av_frame_free(&m_frame);
    av_packet_free(&m_packet);
    avcodec_free_context(&m_context);
}

bool AacDecoder::fail(const char* what, int code)
{
    char text[AV_ERROR_MAX_STRING_SIZE] = { };
    av_strerror(code, text, sizeof(text));
    m_error = std::string(what) + ": " + text;
    return false;
}

bool AacDecoder::open(const std::vector<uint8_t>& config)
{
    const AVCodec* codec = avcodec_find_decoder(AV_CODEC_ID_AAC);
    if (!codec) {
        m_error = "this FFmpeg has no AAC decoder";
        return false;
    }
    m_context = avcodec_alloc_context3(codec);
    m_packet = av_packet_alloc();
    m_frame = av_frame_alloc();
    if (!m_context || !m_packet || !m_frame) {
        m_error = "no memory for the decoder";
        return false;
    }
    // FFmpeg takes the config as extradata, and reads a little past the end of it.
    m_context->extradata = static_cast<uint8_t*>(av_mallocz(config.size() + AV_INPUT_BUFFER_PADDING_SIZE));
    if (!m_context->extradata) {
        m_error = "no memory for the decoder";
        return false;
    }
    std::memcpy(m_context->extradata, config.data(), config.size());
    m_context->extradata_size = static_cast<int>(config.size());
    int result = avcodec_open2(m_context, codec, nullptr);
    if (result < 0)
        return fail("avcodec_open2", result);
    m_sampleRate = m_context->sample_rate;
    m_channels = m_context->ch_layout.nb_channels;
    return true;
}

bool AacDecoder::decode(const uint8_t* frame, size_t size, std::vector<int16_t>& pcm)
{
    if (!m_context) {
        m_error = "the decoder isn't open";
        return false;
    }
    // A packet of its own, since FFmpeg reads a little past the end of one too.
    int result = av_new_packet(m_packet, static_cast<int>(size));
    if (result < 0)
        return fail("av_new_packet", result);
    std::memcpy(m_packet->data, frame, size);
    result = avcodec_send_packet(m_context, m_packet);
    av_packet_unref(m_packet);
    if (result < 0)
        return fail("avcodec_send_packet", result);
    while ((result = avcodec_receive_frame(m_context, m_frame)) >= 0) {
        if (m_frame->format != AV_SAMPLE_FMT_FLTP) {
            av_frame_unref(m_frame);
            m_error = "the decoder gave a sample format other than planar float";
            return false;
        }
        int channels = m_frame->ch_layout.nb_channels;
        int samples = m_frame->nb_samples;
        m_sampleRate = m_frame->sample_rate;
        m_channels = channels;
        appendInterleavedPcm16(pcm, samples, channels, [&](size_t channel) {
            return reinterpret_cast<const float*>(m_frame->extended_data[channel]);
        });
        av_frame_unref(m_frame);
    }
    if (result != AVERROR(EAGAIN) && result != AVERROR_EOF)
        return fail("avcodec_receive_frame", result);
    return true;
}

} // namespace Media
