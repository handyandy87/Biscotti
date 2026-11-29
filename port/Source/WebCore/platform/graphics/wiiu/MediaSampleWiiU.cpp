#include "config.h"
#include "MediaSampleWiiU.h"

#if ENABLE(MEDIA_SOURCE)

namespace WebCore {

// A sample with no duration would take no room in WebCore's buffered ranges.
static constexpr int32_t emptyDurationRate = 50;

Ref<MediaSampleWiiU> MediaSampleWiiU::create(std::shared_ptr<const Media::Track> track, Media::Sample&& sample)
{
    uint32_t timescale = track->timescale ? track->timescale : 1;
    MediaTime presentationTime(sample.presentationTime, timescale);
    MediaTime decodeTime(sample.decodeTime, timescale);
    MediaTime duration = sample.duration ? MediaTime(sample.duration, timescale) : MediaTime(1, emptyDurationRate);
    // Every AAC frame decodes on its own.
    bool sync = sample.keyframe || track->kind == Media::TrackKind::Audio;
    auto shared = std::make_shared<Media::Sample>(WTFMove(sample));
    return adoptRef(*new MediaSampleWiiU(WTFMove(track), WTFMove(shared), presentationTime, decodeTime, duration,
        sync ? IsSync : None));
}

MediaSampleWiiU::MediaSampleWiiU(std::shared_ptr<const Media::Track> track, std::shared_ptr<Media::Sample> sample,
    const MediaTime& presentationTime, const MediaTime& decodeTime, const MediaTime& duration, SampleFlags flags)
    : m_track(WTFMove(track))
    , m_sample(WTFMove(sample))
    , m_presentationTime(presentationTime)
    , m_decodeTime(decodeTime)
    , m_duration(duration)
    , m_flags(flags)
{
}

const Media::Sample& MediaSampleWiiU::forSink() const
{
    uint32_t timescale = m_track->timescale ? m_track->timescale : 1;
    m_sample->presentationTime = m_presentationTime.toTimeScale(timescale).timeValue();
    m_sample->decodeTime = m_decodeTime.toTimeScale(timescale).timeValue();
    m_sample->duration = static_cast<uint32_t>(std::max<int64_t>(m_duration.toTimeScale(timescale).timeValue(), 1));
    return *m_sample;
}

FloatSize MediaSampleWiiU::presentationSize() const
{
    if (m_track->kind != Media::TrackKind::Video)
        return { };
    return { static_cast<float>(m_track->width), static_cast<float>(m_track->height) };
}

void MediaSampleWiiU::offsetTimestampsBy(const MediaTime& offset)
{
    m_presentationTime += offset;
    m_decodeTime += offset;
}

void MediaSampleWiiU::setTimestamps(const MediaTime& presentationTime, const MediaTime& decodeTime)
{
    m_presentationTime = presentationTime;
    m_decodeTime = decodeTime;
}

Ref<MediaSample> MediaSampleWiiU::createNonDisplayingCopy() const
{
    return adoptRef(*new MediaSampleWiiU(m_track, m_sample, m_presentationTime, m_decodeTime, m_duration,
        static_cast<SampleFlags>(m_flags | IsNonDisplaying)));
}

} // namespace WebCore

#endif // ENABLE(MEDIA_SOURCE)
