// A sample a SourceBuffer parsed, as WebCore keeps it buffered. Its bytes and its track's setup are
// shared with its non-displaying copies. The times are WebCore's, since timestampOffset moves them,
// and forSink() writes them back in the track's timescale.

#pragma once

#if ENABLE(MEDIA_SOURCE)

#include "Demuxer.h"
#include "MediaSample.h"
#include <memory>

namespace WebCore {

class MediaSampleWiiU final : public MediaSample {
public:
    static Ref<MediaSampleWiiU> create(std::shared_ptr<const Media::Track>, Media::Sample&&);

    const std::shared_ptr<const Media::Track>& track() const { return m_track; }
    // Only good until the next call on any copy of this sample.
    const Media::Sample& forSink() const;

    MediaTime presentationTime() const final { return m_presentationTime; }
    MediaTime decodeTime() const final { return m_decodeTime; }
    MediaTime duration() const final { return m_duration; }
    TrackID trackID() const final { return m_track->id; }
    size_t sizeInBytes() const final { return m_sample->data.size(); }
    FloatSize presentationSize() const final;
    void offsetTimestampsBy(const MediaTime&) final;
    void setTimestamps(const MediaTime& presentationTime, const MediaTime& decodeTime) final;
    Ref<MediaSample> createNonDisplayingCopy() const final;
    SampleFlags flags() const final { return m_flags; }
    PlatformSample platformSample() const final { return { PlatformSample::None, { nullptr } }; }
    PlatformSample::Type platformSampleType() const final { return PlatformSample::None; }

private:
    MediaSampleWiiU(std::shared_ptr<const Media::Track>, std::shared_ptr<Media::Sample>, const MediaTime& presentationTime,
        const MediaTime& decodeTime, const MediaTime& duration, SampleFlags);

    std::shared_ptr<const Media::Track> m_track;
    std::shared_ptr<Media::Sample> m_sample;
    MediaTime m_presentationTime;
    MediaTime m_decodeTime;
    MediaTime m_duration;
    SampleFlags m_flags;
};

} // namespace WebCore

#endif // ENABLE(MEDIA_SOURCE)
