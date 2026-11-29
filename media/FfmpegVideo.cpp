// The decoder in FfmpegVideo.h.

#include "FfmpegVideo.h"

#include "Mpeg2.h"
#include "SupportAnswer.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/error.h>
#include <libavutil/frame.h>
#include <libavutil/mathematics.h>
}

#include <cmath>
#include <cstring>

namespace Media {

namespace {

AVCodecID codecId(VideoCodec codec)
{
    return codec == VideoCodec::Mpeg2 ? AV_CODEC_ID_MPEG2VIDEO : AV_CODEC_ID_NONE;
}

// The packets' times go in as microseconds, and the pictures' come out the same way.
constexpr double kMicros = 1e6;

const char* refusal(int chromaFormat)
{
    return chromaFormat == 2 ? "4:2:2 MPEG-2, and only 4:2:0 plays" : "4:4:4 MPEG-2, and only 4:2:0 plays";
}

} // namespace

std::unique_ptr<SoftwareCodec> FfmpegVideoCodec::make(VideoCodec codec)
{
    if (!hasDecoder(codec))
        return nullptr;
    return std::unique_ptr<SoftwareCodec>(new FfmpegVideoCodec(codec));
}

FfmpegVideoCodec::FfmpegVideoCodec(VideoCodec codec)
    : m_codec(codec)
{
}

FfmpegVideoCodec::~FfmpegVideoCodec()
{
    close();
}

const char* FfmpegVideoCodec::name() const
{
    return codecLabel(m_codec);
}

bool FfmpegVideoCodec::open(int, int)
{
    close();
    const AVCodec* decoder = avcodec_find_decoder(codecId(m_codec));
    if (!decoder)
        return false;
    m_context = avcodec_alloc_context3(decoder);
    m_frame = av_frame_alloc();
    m_packet = av_packet_alloc();
    if (m_context)
        m_context->pkt_timebase = { 1, 1000000 };
    if (!m_context || !m_frame || !m_packet || avcodec_open2(m_context, decoder, nullptr) < 0) {
        close();
        return false;
    }
    m_pulled = m_draining = false;
    m_refused = nullptr;
    m_sent = m_received = 0;
    m_lastTime = 0;
    return true;
}

void FfmpegVideoCodec::close()
{
    av_packet_free(&m_packet);
    av_frame_free(&m_frame);
    avcodec_free_context(&m_context);
}

bool FfmpegVideoCodec::pull()
{
    if (!m_context)
        return false;
    av_frame_unref(m_frame);
    int code = avcodec_receive_frame(m_context, m_frame);
    if (code == AVERROR_EOF && m_draining) {
        // Everything held back is out, and the decoder takes units again from here.
        avcodec_flush_buffers(m_context);
        m_draining = false;
        m_sent = m_received = 0;
    }
    return code >= 0;
}

int FfmpegVideoCodec::send(const VodReader::Unit& unit)
{
    if (!m_context || m_refused)
        return -1;
    // A keyframe carries the sequence header, which says the chroma format before anything decodes.
    if (unit.keyframe) {
        int chroma = Mpeg2::chromaFormatIn(unit.data.data(), unit.data.size());
        if (chroma > 1) {
            m_refused = refusal(chroma);
            return -1;
        }
    }
    if (av_new_packet(m_packet, static_cast<int>(unit.data.size())) < 0)
        return -1;
    memcpy(m_packet->data, unit.data.data(), unit.data.size());
    m_packet->pts = static_cast<int64_t>(std::llround(unit.time * kMicros));
    m_packet->dts = AV_NOPTS_VALUE;
    m_packet->duration = static_cast<int64_t>(std::llround(unit.duration * kMicros));
    int code = avcodec_send_packet(m_context, m_packet);
    if (code == AVERROR(EAGAIN) && !m_pulled) {
        // The decoder wants its last picture taken first.
        m_pulled = pull();
        code = avcodec_send_packet(m_context, m_packet);
    }
    av_packet_unref(m_packet);
    if (code < 0)
        return -1;
    ++m_sent;
    return 1;
}

bool FfmpegVideoCodec::receive(YuvPicture& picture)
{
    if (m_pulled)
        m_pulled = false;
    else if (!pull())
        return false;
    if (m_frame->format != AV_PIX_FMT_YUV420P && m_frame->format != AV_PIX_FMT_YUVJ420P) {
        // 4:2:2 and 4:4:4 have planes of other sizes. A stream whose keyframes said so never gets
        // here, so this is one that didn't.
        bool full = m_frame->format == AV_PIX_FMT_YUV444P || m_frame->format == AV_PIX_FMT_YUVJ444P;
        m_refused = refusal(full ? 3 : 2);
        return false;
    }
    ++m_received;
    int64_t at = m_frame->best_effort_timestamp;
    m_lastTime = at == AV_NOPTS_VALUE ? m_lastTime : static_cast<double>(at) / kMicros;
    for (int plane = 0; plane < 3; ++plane) {
        picture.planes[plane] = m_frame->data[plane];
        picture.strides[plane] = m_frame->linesize[plane];
    }
    picture.width = m_frame->width;
    picture.height = m_frame->height;
    picture.time = m_lastTime;
    picture.interlaced = m_frame->flags & AV_FRAME_FLAG_INTERLACED;
    picture.topFieldFirst = m_frame->flags & AV_FRAME_FLAG_TOP_FIELD_FIRST;
    return true;
}

void FfmpegVideoCodec::reset()
{
    if (!m_context)
        return;
    avcodec_flush_buffers(m_context);
    m_pulled = m_draining = false;
    m_sent = m_received = 0;
}

void FfmpegVideoCodec::drain()
{
    if (!m_context || m_draining)
        return;
    // A picture waiting to come out first, then the ones held back.
    avcodec_send_packet(m_context, nullptr);
    m_draining = true;
}

int FfmpegVideoCodec::held() const
{
    // An MPEG-2 decoder holds back one reference picture at most.
    int held = m_sent - m_received;
    return held < 0 ? 0 : held > 1 ? 1 : held;
}

} // namespace Media
