#include "config.h"
#include "MediaSourcePrivateWiiU.h"

#if ENABLE(MEDIA_SOURCE)

#include "ContentType.h"
#include "MediaPlayerPrivateWiiU.h"
#include "SampleSink.h"
#include "SourceBufferPrivateWiiU.h"
#include <coreinit/debug.h>
#include <wtf/MonotonicTime.h>

namespace WebCore {

Ref<MediaSourcePrivateWiiU> MediaSourcePrivateWiiU::open(MediaSourcePrivateClient& client, MediaPlayerPrivateWiiU& player)
{
    auto mediaSource = adoptRef(*new MediaSourcePrivateWiiU(client, player));
    client.setPrivateAndOpen(mediaSource.copyRef());
    return mediaSource;
}

MediaSourcePrivateWiiU::MediaSourcePrivateWiiU(MediaSourcePrivateClient& client, MediaPlayerPrivateWiiU& player)
    : MediaSourcePrivate(client)
    , m_player(player)
{
}

MediaSourcePrivateWiiU::~MediaSourcePrivateWiiU() = default;

RefPtr<MediaPlayerPrivateInterface> MediaSourcePrivateWiiU::player() const
{
    return m_player.get();
}

void MediaSourcePrivateWiiU::setPlayer(MediaPlayerPrivateInterface* player)
{
    m_player = dynamicDowncast<MediaPlayerPrivateWiiU>(player);
}

void MediaSourcePrivateWiiU::setSink(Media::SampleSink* sink)
{
    m_sink = sink;
    for (auto& sourceBuffer : m_sourceBuffers)
        downcast<SourceBufferPrivateWiiU>(*sourceBuffer).setSink(sink);
    if (sink && duration().isValid())
        sink->setDuration(duration().toDouble());
}

void MediaSourcePrivateWiiU::refeed(const MediaTime& time)
{
    OSReport("media: MSE feeds the player again from %.3f s\n", time.toDouble());
    if (m_sink && duration().isValid())
        m_sink->setDuration(duration().toDouble());
    for (auto& sourceBuffer : m_sourceBuffers) {
        auto& wiiuSourceBuffer = downcast<SourceBufferPrivateWiiU>(*sourceBuffer);
        wiiuSourceBuffer.sinkRestarted();
        wiiuSourceBuffer.seekToTime(time);
    }
}

void MediaSourcePrivateWiiU::traceState(double currentTime, int readyState)
{
    if (!mseTraceOn())
        return;
    double now = MonotonicTime::now().secondsSinceEpoch().seconds();
    if (now < m_traceNext)
        return;
    m_traceNext = now + 1;
    OSReport("media: MSE trace: at %.3f s, ready state %d, duration %.3f s\n", currentTime, readyState, duration().toDouble());
    for (auto& sourceBuffer : m_sourceBuffers)
        downcast<SourceBufferPrivateWiiU>(*sourceBuffer).traceState();
}

MediaSourcePrivate::AddStatus MediaSourcePrivateWiiU::addSourceBuffer(const ContentType& type, const MediaSourceConfiguration&,
    RefPtr<SourceBufferPrivate>& sourceBuffer)
{
    if (!MediaPlayerPrivateWiiU::supportsMediaSourceType(type))
        return AddStatus::NotSupported;
    unsigned number = static_cast<unsigned>(m_sourceBuffers.size() + 1);
    auto wiiuSourceBuffer = SourceBufferPrivateWiiU::create(*this, type, number);
    wiiuSourceBuffer->setSink(m_sink);
    OSReport("media: MSE source buffer %u for %s\n", number, type.raw().utf8().data());
    m_sourceBuffers.append(wiiuSourceBuffer.copyRef());
    sourceBuffer = WTFMove(wiiuSourceBuffer);
    sourceBuffer->setMediaSourceDuration(duration());
    return AddStatus::Ok;
}

void MediaSourcePrivateWiiU::notifyActiveSourceBuffersChanged()
{
    if (RefPtr player = m_player.get())
        player->mediaSourceTracksChanged();
}

void MediaSourcePrivateWiiU::durationChanged(const MediaTime& duration)
{
    MediaSourcePrivate::durationChanged(duration);
    if (m_sink && duration.isValid())
        m_sink->setDuration(duration.toDouble());
    if (RefPtr player = m_player.get())
        player->mediaSourceDurationChanged();
}

void MediaSourcePrivateWiiU::bufferedChanged(const PlatformTimeRanges& buffered)
{
    MediaSourcePrivate::bufferedChanged(buffered);
    if (RefPtr player = m_player.get())
        player->mediaSourceBufferedChanged();
}

MediaPlayer::ReadyState MediaSourcePrivateWiiU::mediaPlayerReadyState() const
{
    RefPtr player = m_player.get();
    return player ? player->readyState() : MediaPlayer::ReadyState::HaveNothing;
}

void MediaSourcePrivateWiiU::setMediaPlayerReadyState(MediaPlayer::ReadyState state)
{
    if (RefPtr player = m_player.get())
        player->setMediaSourceReadyState(state);
}

void MediaSourcePrivateWiiU::markEndOfStream(EndOfStreamStatus status)
{
    MediaSourcePrivate::markEndOfStream(status);
    OSReport("media: MSE end of stream at %.3f s%s\n", duration().toDouble(), status == EndOfStreamStatus::NoError ? "" : ", with an error");
    RefPtr player = m_player.get();
    if (!player)
        return;
    if (status == EndOfStreamStatus::NoError)
        player->mediaSourceEnded(true);
    else {
        OSReport("media: MSE %s error, the player stops\n", status == EndOfStreamStatus::DecodeError ? "decode" : "network");
        player->mediaSourceFailed(status == EndOfStreamStatus::DecodeError ? MediaPlayer::NetworkState::DecodeError : MediaPlayer::NetworkState::NetworkError);
    }
}

void MediaSourcePrivateWiiU::unmarkEndOfStream()
{
    MediaSourcePrivate::unmarkEndOfStream();
    if (RefPtr player = m_player.get())
        player->mediaSourceEnded(false);
}

} // namespace WebCore

#endif // ENABLE(MEDIA_SOURCE)
