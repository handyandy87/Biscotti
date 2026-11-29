// Video decoded by FFmpeg, as a SoftwareCodec: MPEG-2 today. One picture in a unit, YUV 4:2:0 out
// in the order they're shown, with the picture's interlaced and top field first flags. FFmpeg is
// built without threads, so a decode runs on the caller's thread. The decoder is whichever the
// app's FFmpeg set has, and make() gives none for a codec the set leaves out. A unit's picture type
// is the one its demuxer read.

#pragma once

#include "SoftwareVideo.h"

#include <cstdint>
#include <memory>

struct AVCodecContext;
struct AVFrame;
struct AVPacket;

namespace Media {

class FfmpegVideoCodec final : public SoftwareCodec {
public:
    // Null when the build has no decoder for codec.
    static std::unique_ptr<SoftwareCodec> make(VideoCodec);

    ~FfmpegVideoCodec() override;

    const char* name() const override;
    bool open(int width, int height) override;
    void close() override;
    int send(const VodReader::Unit&) override;
    bool receive(YuvPicture&) override;
    void drain() override;
    int held() const override;
    const char* refused() const override { return m_refused; }
    void reset() override;

private:
    explicit FfmpegVideoCodec(VideoCodec);
    // Takes the next picture the decoder has into m_frame. False for none.
    bool pull();

    VideoCodec m_codec;
    AVCodecContext* m_context { nullptr };
    AVFrame* m_frame { nullptr };
    AVPacket* m_packet { nullptr };
    // A picture pulled to make room for the next unit, waiting for receive().
    bool m_pulled { false };
    bool m_draining { false };
    // Why the stream can't play: a chroma format other than 4:2:0, whose planes the pool can't hold.
    const char* m_refused { nullptr };
    int m_sent { 0 };
    int m_received { 0 };
    double m_lastTime { 0 };
};

} // namespace Media
