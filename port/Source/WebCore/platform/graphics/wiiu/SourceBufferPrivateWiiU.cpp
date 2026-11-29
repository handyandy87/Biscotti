#include "config.h"
#include "SourceBufferPrivateWiiU.h"

#if ENABLE(MEDIA_SOURCE)

#include "AudioTrackPrivate.h"
#include "ContentType.h"
#include "MediaDescription.h"
#include "MediaPlayerPrivateWiiU.h"
#include "MediaSampleWiiU.h"
#include "MediaSourcePrivateWiiU.h"
#include "SampleSink.h"
#include "SharedBuffer.h"
#include "VideoTrackPrivate.h"
#include <algorithm>
#include <coreinit/debug.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <wtf/TZoneMallocInlines.h>

namespace WebCore {

// What WebCore may keep buffered for one SourceBuffer, well under its desktop default, since the
// console has 1 GB for everything. 40 MiB is over a minute of 720p at 4 Mbps.
static constexpr size_t videoBufferBytes = 40 * MB;
static constexpr size_t audioBufferBytes = 6 * MB;

// The codec by family only, so a quality switch to another profile or level passes WebCore's check
// that a later init segment's codecs match the first one's.
class MediaDescriptionWiiU final : public MediaDescription {
public:
    static Ref<MediaDescriptionWiiU> create(bool video) { return adoptRef(*new MediaDescriptionWiiU(video)); }

    bool isVideo() const final { return m_video; }
    bool isAudio() const final { return !m_video; }
    bool isText() const final { return false; }

private:
    explicit MediaDescriptionWiiU(bool video)
        : MediaDescription(video ? "avc1"_s : "mp4a"_s)
        , m_video(video)
    {
    }

    bool m_video;
};

class AudioTrackPrivateWiiU final : public AudioTrackPrivate {
    WTF_MAKE_TZONE_ALLOCATED_INLINE(AudioTrackPrivateWiiU);
public:
    static Ref<AudioTrackPrivateWiiU> create(TrackID id) { return adoptRef(*new AudioTrackPrivateWiiU(id)); }
    TrackID id() const final { return m_id; }

private:
    explicit AudioTrackPrivateWiiU(TrackID id)
        : m_id(id)
    {
    }

    TrackID m_id;
};

class VideoTrackPrivateWiiU final : public VideoTrackPrivate {
    WTF_MAKE_TZONE_ALLOCATED_INLINE(VideoTrackPrivateWiiU);
public:
    static Ref<VideoTrackPrivateWiiU> create(TrackID id) { return adoptRef(*new VideoTrackPrivateWiiU(id)); }
    TrackID id() const final { return m_id; }

private:
    explicit VideoTrackPrivateWiiU(TrackID id)
        : m_id(id)
    {
    }

    TrackID m_id;
};

bool mseTraceOn()
{
    static const bool on = [] {
        const char* value = getenv("WEBKIT_MSE_TRACE");
        bool enabled = value && *value && strcmp(value, "0");
        if (enabled)
            OSReport("media: MSE trace on (WEBKIT_MSE_TRACE)\n");
        return enabled;
    }();
    return on;
}

static std::string rangesText(const PlatformTimeRanges& ranges)
{
    if (!ranges.length())
        return "nothing";
    std::string text;
    for (unsigned index = 0; index < ranges.length(); ++index) {
        char range[64];
        snprintf(range, sizeof(range), "%s%.3f-%.3f", index ? ", " : "", ranges.start(index).toDouble(), ranges.end(index).toDouble());
        text += range;
    }
    return text;
}

Ref<SourceBufferPrivateWiiU> SourceBufferPrivateWiiU::create(MediaSourcePrivateWiiU& mediaSource, const ContentType& type, unsigned number)
{
    bool audioOnly = type.containerType().convertToASCIILowercase().startsWith("audio/"_s);
    return adoptRef(*new SourceBufferPrivateWiiU(mediaSource, audioOnly, number));
}

SourceBufferPrivateWiiU::SourceBufferPrivateWiiU(MediaSourcePrivateWiiU& mediaSource, bool audioOnly, unsigned number)
    : SourceBufferPrivate(mediaSource)
    , m_parser(*this)
    , m_audioOnly(audioOnly)
    , m_number(number)
{
}

SourceBufferPrivateWiiU::~SourceBufferPrivateWiiU() = default;

void SourceBufferPrivateWiiU::setSink(Media::SampleSink* sink)
{
    m_sink = sink;
    m_configured.clear();
}

Ref<MediaPromise> SourceBufferPrivateWiiU::appendInternal(Ref<SharedBuffer>&& data)
{
    unsigned inits = m_inits;
    ++m_appends;
    m_appendSamples = 0;
    bool read = true;
    data->forEachSegment([&](std::span<const uint8_t> segment) {
        if (read)
            read = m_parser.append(segment.data(), segment.size());
    });
    if (mseTraceOn()) {
        char what[160];
        if (m_appendSamples) {
            snprintf(what, sizeof(what), "%u samples from %.3f to %.3f s, the first %s", m_appendSamples, m_appendStart, m_appendEnd,
                m_appendKeyframe ? "a keyframe" : "not a keyframe");
        } else
            snprintf(what, sizeof(what), "no samples");
        OSReport("media: MSE trace: buffer %u append %u: %u bytes, %s%s, timestampOffset %.3f%s\n", m_number, m_appends, static_cast<unsigned>(data->size()),
            m_inits != inits ? "an init segment and " : "", what, timestampOffset().toDouble(), read ? "" : ", failed");
    }
    if (read)
        return MediaPromise::createAndResolve();
    OSReport("media: an MSE append failed: %s\n", m_parser.error().c_str());
    return MediaPromise::createAndReject(PlatformMediaError::ParsingError);
}

Ref<MediaPromise> SourceBufferPrivateWiiU::removeCodedFrames(const MediaTime& start, const MediaTime& end, const MediaTime& currentTime)
{
    if (mseTraceOn())
        OSReport("media: MSE trace: buffer %u remove %.3f to %.3f s at %.3f s\n", m_number, start.toDouble(), end.toDouble(), currentTime.toDouble());
    return SourceBufferPrivate::removeCodedFrames(start, end, currentTime);
}

void SourceBufferPrivateWiiU::traceState()
{
    std::string buffered;
    for (auto& ranges : trackBuffersRanges())
        buffered += (buffered.empty() ? "" : " / ") + rangesText(ranges);
    OSReport("media: MSE trace: buffer %u holds %s, %u appends, %u samples read, %u to the player, %u times it was full%s\n", m_number,
        buffered.empty() ? "no tracks" : buffered.c_str(), m_appends, m_samples, m_enqueued, m_notReady, m_sink ? "" : ", no player");
}

void SourceBufferPrivateWiiU::resetParserStateInternal()
{
    m_parser.reset();
}

void SourceBufferPrivateWiiU::removedFromMediaSource()
{
    m_sink = nullptr;
    m_configured.clear();
    SourceBufferPrivate::removedFromMediaSource();
}

bool SourceBufferPrivateWiiU::canSwitchToType(const ContentType& type)
{
    return MediaPlayerPrivateWiiU::supportsMediaSourceType(type);
}

size_t SourceBufferPrivateWiiU::platformMaximumBufferSize() const
{
    return m_audioOnly ? audioBufferBytes : videoBufferBytes;
}

void SourceBufferPrivateWiiU::initSegment(const std::vector<std::shared_ptr<const Media::Track>>& tracks)
{
    ++m_inits;
    InitializationSegment segment;
    // Invalid reads as unknown, and the page's duration stands.
    segment.duration = MediaTime::invalidTime();
    for (auto& track : tracks) {
        if (track->kind == Media::TrackKind::Video) {
            OSReport("media: MSE init segment %u, track %u: video %ux%u\n", m_inits, track->id, track->width, track->height);
            InitializationSegment::VideoTrackInformation info { MediaDescriptionWiiU::create(true), VideoTrackPrivateWiiU::create(track->id) };
            segment.videoTracks.append(WTFMove(info));
        } else {
            OSReport("media: MSE init segment %u, track %u: audio %u Hz, %u channels\n", m_inits, track->id, track->sampleRate,
                track->channels);
            InitializationSegment::AudioTrackInformation info { MediaDescriptionWiiU::create(false), AudioTrackPrivateWiiU::create(track->id) };
            segment.audioTracks.append(WTFMove(info));
        }
    }
    didReceiveInitializationSegment(WTFMove(segment));
}

void SourceBufferPrivateWiiU::sample(const std::shared_ptr<const Media::Track>& track, Media::Sample&& sample)
{
    ++m_samples;
    double timescale = track->timescale ? track->timescale : 1;
    double start = sample.presentationTime / timescale;
    double end = (sample.presentationTime + sample.duration) / timescale;
    if (!m_appendSamples++) {
        m_appendStart = start;
        m_appendEnd = end;
        m_appendKeyframe = sample.keyframe || track->kind == Media::TrackKind::Audio;
    }
    m_appendStart = std::min(m_appendStart, start);
    m_appendEnd = std::max(m_appendEnd, end);
    didReceiveSample(MediaSampleWiiU::create(track, WTFMove(sample)));
}

void SourceBufferPrivateWiiU::flush(TrackID trackID)
{
    if (m_sink)
        m_sink->flush(trackID);
}

void SourceBufferPrivateWiiU::enqueueSample(Ref<MediaSample>&& sample, TrackID trackID)
{
    if (!m_sink || sample->platformSampleType() != PlatformSample::None)
        return;
    auto& wiiuSample = static_cast<MediaSampleWiiU&>(sample.get());
    auto& track = wiiuSample.track();
    auto configured = m_configured.find(trackID);
    if (configured == m_configured.end() || configured->value != track) {
        m_sink->configure(*track);
        m_configured.set(trackID, track);
    }
    m_sink->enqueue(trackID, wiiuSample.forSink(), track->timescale);
    ++m_enqueued;
}

void SourceBufferPrivateWiiU::allSamplesInTrackEnqueued(TrackID trackID)
{
    if (m_sink)
        m_sink->endOfTrack(trackID);
}

bool SourceBufferPrivateWiiU::isReadyForMoreSamples(TrackID trackID)
{
    bool ready = m_sink && m_sink->readyForMore(trackID);
    m_notReady += !ready;
    return ready;
}

void SourceBufferPrivateWiiU::notifyClientWhenReadyForMoreSamples(TrackID trackID)
{
    if (!m_sink)
        return;
    m_sink->whenReadyForMore(trackID, [weakThis = ThreadSafeWeakPtr { *this }, trackID] {
        if (RefPtr protectedThis = weakThis.get())
            protectedThis->provideMediaData(trackID);
    });
}

} // namespace WebCore

#endif // ENABLE(MEDIA_SOURCE)
