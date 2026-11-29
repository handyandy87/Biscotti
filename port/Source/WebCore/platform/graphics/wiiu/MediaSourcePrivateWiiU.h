// A page's MediaSource on the Wii U. Its SourceBuffers all feed the one SampleSink of the element's
// player, and the ready state WebCore works out from what's buffered goes to MediaPlayerPrivateWiiU.
// Every call comes on the main thread.

#pragma once

#if ENABLE(MEDIA_SOURCE)

#include "MediaSourcePrivate.h"
#include "MediaSourcePrivateClient.h"

namespace Media {
class SampleSink;
}

namespace WebCore {

class MediaPlayerPrivateWiiU;
class SourceBufferPrivateWiiU;

class MediaSourcePrivateWiiU final : public MediaSourcePrivate {
public:
    static Ref<MediaSourcePrivateWiiU> open(MediaSourcePrivateClient&, MediaPlayerPrivateWiiU&);
    ~MediaSourcePrivateWiiU();

    constexpr MediaPlatformType platformType() const final { return MediaPlatformType::WiiU; }
    RefPtr<MediaPlayerPrivateInterface> player() const final;
    void setPlayer(MediaPlayerPrivateInterface*) final;

    // Null while there's no element player behind it.
    void setSink(Media::SampleSink*);
    // The sink started over at time, empty: every track is configured and fed again from there.
    void refeed(const MediaTime&);
    // WEBKIT_MSE_TRACE's lines, at most once a second.
    void traceState(double currentTime, int readyState);

private:
    MediaSourcePrivateWiiU(MediaSourcePrivateClient&, MediaPlayerPrivateWiiU&);

    AddStatus addSourceBuffer(const ContentType&, const MediaSourceConfiguration&, RefPtr<SourceBufferPrivate>&) final;
    void notifyActiveSourceBuffersChanged() final;
    void durationChanged(const MediaTime&) final;
    void bufferedChanged(const PlatformTimeRanges&) final;
    MediaPlayer::ReadyState mediaPlayerReadyState() const final;
    void setMediaPlayerReadyState(MediaPlayer::ReadyState) final;
    void markEndOfStream(EndOfStreamStatus) final;
    void unmarkEndOfStream() final;

    ThreadSafeWeakPtr<MediaPlayerPrivateWiiU> m_player;
    Media::SampleSink* m_sink { nullptr };
    double m_traceNext { 0 };
};

} // namespace WebCore

SPECIALIZE_TYPE_TRAITS_BEGIN(WebCore::MediaSourcePrivateWiiU)
static bool isType(const WebCore::MediaSourcePrivate& mediaSource) { return mediaSource.platformType() == WebCore::MediaPlatformType::WiiU; }
SPECIALIZE_TYPE_TRAITS_END()

#endif // ENABLE(MEDIA_SOURCE)
