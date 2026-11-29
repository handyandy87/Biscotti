// A SourceBuffer on the Wii U: the fragmented MP4 a page appends goes through AppendParser into
// samples WebCore buffers, and what WebCore enqueues goes to the element player's SampleSink. Every
// call comes on the main thread.

#pragma once

#if ENABLE(MEDIA_SOURCE)

#include "AppendParser.h"
#include "SourceBufferPrivate.h"
#include <wtf/HashMap.h>

namespace Media {
class SampleSink;
}

namespace WebCore {

class MediaSourcePrivateWiiU;

// WEBKIT_MSE_TRACE=1 in the environment: a line for each append and remove, and once a second until
// the end of stream what each SourceBuffer holds and what went on to the player.
bool mseTraceOn();

class SourceBufferPrivateWiiU final : public SourceBufferPrivate, private Media::AppendParser::Client {
public:
    // number is the one the log gives it, its place in its MediaSource from 1.
    static Ref<SourceBufferPrivateWiiU> create(MediaSourcePrivateWiiU&, const ContentType&, unsigned number);
    ~SourceBufferPrivateWiiU();

    constexpr MediaPlatformType platformType() const final { return MediaPlatformType::WiiU; }

    void setSink(Media::SampleSink*);
    // The sink lost what it had, so each track is configured again before its next sample.
    void sinkRestarted() { m_configured.clear(); }
    // WEBKIT_MSE_TRACE's line on what it holds.
    void traceState();

private:
    SourceBufferPrivateWiiU(MediaSourcePrivateWiiU&, bool audioOnly, unsigned number);

    Ref<MediaPromise> appendInternal(Ref<SharedBuffer>&&) final;
    void resetParserStateInternal() final;
    void removedFromMediaSource() final;
    bool canSwitchToType(const ContentType&) final;
    size_t platformMaximumBufferSize() const final;
    Ref<MediaPromise> removeCodedFrames(const MediaTime& start, const MediaTime& end, const MediaTime& currentTime) final;

    void flush(TrackID) final;
    void enqueueSample(Ref<MediaSample>&&, TrackID) final;
    void allSamplesInTrackEnqueued(TrackID) final;
    bool isReadyForMoreSamples(TrackID) final;
    void notifyClientWhenReadyForMoreSamples(TrackID) final;

    void initSegment(const std::vector<std::shared_ptr<const Media::Track>>&) final;
    void sample(const std::shared_ptr<const Media::Track>&, Media::Sample&&) final;

    Media::AppendParser m_parser;
    Media::SampleSink* m_sink { nullptr };
    bool m_audioOnly;
    // The setup each track last went to the sink with.
    HashMap<TrackID, std::shared_ptr<const Media::Track>> m_configured;
    // Init segments so far, for the log.
    unsigned m_inits { 0 };
    unsigned m_number;
    // For WEBKIT_MSE_TRACE: appends and samples so far, the samples of the append going on and the
    // times they cover, and the samples that went to the sink and the times it said it was full.
    unsigned m_appends { 0 };
    unsigned m_samples { 0 };
    unsigned m_appendSamples { 0 };
    double m_appendStart { 0 };
    double m_appendEnd { 0 };
    bool m_appendKeyframe { false };
    unsigned m_enqueued { 0 };
    unsigned m_notReady { 0 };
};

} // namespace WebCore

SPECIALIZE_TYPE_TRAITS_BEGIN(WebCore::SourceBufferPrivateWiiU)
static bool isType(const WebCore::SourceBufferPrivate& sourceBuffer) { return sourceBuffer.platformType() == WebCore::MediaPlatformType::WiiU; }
SPECIALIZE_TYPE_TRAITS_END()

#endif // ENABLE(MEDIA_SOURCE)
