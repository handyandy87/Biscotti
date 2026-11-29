// The Wii U's media engine. Each element's player is a Media::ElementPlayer the app makes, a Router
// of the app's underneath, and the picture shows through the video hole, drawn by the screen under
// the page, so WebCore never paints a video frame. A 100 ms timer polls the player and makes
// MediaPlayer's callbacks, all on the main thread, where every call here comes too.
//
// Without a factory from the app (setMediaElementPlayers) it plays nothing: its factory answers
// IsNotSupported to every type, and a player MediaPlayer makes anyway, for a source with no type to
// go by, fails its load with a format error, so the element fires error rather than waiting forever.
//
// One <video> has the screen, the console's one H.264 decoder and the hole at a time: the first to
// load while nobody has it, then the last to play under a touch or a button press, and the one before
// pauses. A play() with no gesture gets it only from one that's paused (media/ScreenOwner.h). <audio>
// elements play side by side.
//
// A MediaSource load feeds the element player's SampleSink through MediaSourcePrivateWiiU, which
// then owns duration, buffered and seekable, and the ready state WebCore works out from what's
// buffered, held at HaveMetadata until the player has a picture or sound to start with.
//
// With Web Audio, a MediaElementAudioSourceNode gets the element's audio through
// AudioSourceProviderWiiU, which hands the element player a tap while a node has it.

#pragma once

#if ENABLE(VIDEO)

#include "DestinationColorSpace.h"
#include "MediaPlayerPrivate.h"
#include "FrameQuality.h"
#include "MediaElementPlayersWiiU.h"
#include "PlatformTimeRanges.h"
#include "Timer.h"
#include <wtf/ThreadSafeWeakPtr.h>
#include <wtf/WeakPtr.h>

namespace Media {
class SampleSink;
template<typename> class ScreenOwner;
}

namespace WebCore {

class AudioSourceProviderWiiU;
class InbandTextTrackPrivateWiiU;
class HTMLMediaElement;
class MediaSourcePrivateWiiU;

class MediaPlayerPrivateWiiU final : public MediaPlayerPrivateInterface, public ThreadSafeRefCountedAndCanMakeThreadSafeWeakPtr<MediaPlayerPrivateWiiU, WTF::DestructionThread::Main> {
public:
    static void registerMediaEngine(MediaEngineRegistrar);
    // Every player lets go of its element player, for when the app clears the factory. They read
    // as having nothing from then on.
    static void dropElementPlayers();

    static Ref<MediaPlayerPrivateWiiU> create(MediaPlayer& player) { return adoptRef(*new MediaPlayerPrivateWiiU(player)); }
    ~MediaPlayerPrivateWiiU();

    void ref() const final { ThreadSafeRefCountedAndCanMakeThreadSafeWeakPtr::ref(); }
    void deref() const final { ThreadSafeRefCountedAndCanMakeThreadSafeWeakPtr::deref(); }

    constexpr MediaPlayerType mediaPlayerType() const final { return MediaPlayerType::WiiU; }

    void load(const String&) final;
#if ENABLE(MEDIA_SOURCE)
    void load(const URL&, const LoadOptions&, MediaSourcePrivateClient&) final;
#endif
#if ENABLE(MEDIA_STREAM)
    void load(MediaStreamPrivate&) final { fail(); }
#endif
    void cancelLoad() final;
    void prepareToPlay() final;
    void setPreload(MediaPlayer::Preload) final;

    void play() final;
    void pause() final;
    bool paused() const final;

    String engineDescription() const final { return "WiiU"_s; }

    FloatSize naturalSize() const final;
    bool hasVideo() const final;
    bool hasAudio() const final;
    // Only where the page has the Fullscreen API, which an app turns on per page.
    bool supportsFullscreen() const final { return true; }

    void setPageIsVisible(bool) final { }

    MediaTime duration() const final;
    MediaTime currentTime() const final;
    bool timeIsProgressing() const final;

    void seekToTarget(const SeekTarget&) final;
    bool seeking() const final;

    // The page's rate goes to the element player, and rate() is what plays: the page's, under the
    // most the media plays at. A lower one than the page asked reaches the element through
    // rateChanged(), and the element takes it as its playbackRate.
    void setRateDouble(double) final;
    double rate() const final;
    double effectiveRate() const final { return paused() ? 0 : rate(); }

    void setVolumeDouble(double) final;
    void setMuted(bool) final;

    // The full-screen player's HQ button: a stream's variant above the one playing, and the step up.
    bool hasHigherQuality() const;
    bool stepQualityUp();
    // The fastest playbackRate this media plays at, 0 when it plays every rate at 1, as live does.
    double maxRate() const;
    // A menu's quality choice: a stream's variants, the one playing, -1 before there is one, and
    // whether the player picks, and a variant to stay on or -1 for the player's pick.
    struct QualityChoice {
        std::string name;
        unsigned width { 0 };
        unsigned height { 0 };
        unsigned bandwidth { 0 };
        double frameRate { 0 };
    };
    struct QualityChoices {
        std::vector<QualityChoice> variants;
        int playing { -1 };
        bool automatic { true };
    };
    QualityChoices qualities() const;
    // The page's getVideoPlaybackQuality(): the player's shown and dropped pictures, with MEDIA_QUALITY=0
    // for the element's 0 of 0.
    std::optional<VideoPlaybackQualityMetrics> videoPlaybackQualityMetrics() final;
    bool setQuality(int index);
    // The media's audio tracks for a player's list, by name and language, none with fewer than two.
    struct AudioChoice {
        std::string label;
        std::string language;
    };
    struct AudioChoices {
        std::vector<AudioChoice> tracks;
        int playing { -1 };
    };
    AudioChoices audioTracks() const;
    bool setAudioTrack(int index);

    MediaPlayer::NetworkState networkState() const final;
    MediaPlayer::ReadyState readyState() const final;

    const PlatformTimeRanges& seekable() const final { return m_seekable; }
    MediaTime minTimeSeekable() const final;
    MediaTime maxTimeSeekable() const final;
    const PlatformTimeRanges& buffered() const final { return m_buffered; }
    bool didLoadingProgress() const final;

    // Clears the picture's rect while this element holds the hole and a picture is up, so the screen's
    // video shows through. RenderVideo isn't a block, so the hole's own painted clear never reaches it.
    void paint(GraphicsContext&, const FloatRect&) final;
    DestinationColorSpace colorSpace() final { return DestinationColorSpace::SRGB(); }

    bool ended() const final;
    MediaPlayer::MovieLoadType movieLoadType() const final;

#if ENABLE(MEDIA_SOURCE)
    // video/mp4 or audio/mp4 with codecs the console decodes.
    static bool supportsMediaSourceType(const ContentType&);

    void mediaSourceTracksChanged();
    void mediaSourceDurationChanged();
    void mediaSourceBufferedChanged();
    void setMediaSourceReadyState(MediaPlayer::ReadyState);
    void mediaSourceEnded(bool);
    // endOfStream("decode") or ("network"): the backend stops playing what it has queued, and the
    // player reports the error until the page appends or ends again.
    void mediaSourceFailed(MediaPlayer::NetworkState);
#endif

#if ENABLE(WEB_AUDIO)
    // Made with the player and kept until it goes, since the render thread asks for it.
    AudioSourceProvider* audioSourceProvider() final;
#endif

private:
    friend class VideoOwner;
    friend class Media::ScreenOwner<MediaPlayerPrivateWiiU>;

    explicit MediaPlayerPrivateWiiU(MediaPlayer&);

    void fail(const char* what = "a load with no type to go by");
    bool makeElementPlayer();
    void logFrameQuality(unsigned shown, unsigned dropped, bool playing);
    void startLoad();
    void update();
    // The stream's own text tracks: new ones go to the element, all go at a new load, and the one
    // to fetch follows the modes the page or the app set.
    void addTextTracks();
    void removeTextTracks();
    void textTrackModeChanged();
    // Another video took the screen.
    void yieldScreen();
    // This one took it, and loads again from where it was parked.
    void screenTaken();
#if ENABLE(MEDIA_SOURCE)
    void dropMediaSource();
    void reportReadyState();
#endif

    ThreadSafeWeakPtr<MediaPlayer> m_player;
    // A <video>'s element, for the hole. Null for <audio>.
    WeakPtr<HTMLMediaElement> m_element;
    bool m_video { false };
    std::unique_ptr<Media::ElementPlayer> m_elementPlayer;
    std::string m_url;
    bool m_loadStarted { false };
    MediaPlayer::Preload m_preload { MediaPlayer::Preload::Auto };
    Timer m_timer;
    PlatformTimeRanges m_buffered;
    PlatformTimeRanges m_seekable;
    bool m_wasPaused { true };
    Media::FrameQuality m_frameQuality;
    double m_rate { 1 };
    // A play() found another video with the screen, so the player stayed paused.
    bool m_playRefused { false };
    bool m_presenting { false };
    MediaPlayer::NetworkState m_failedState { MediaPlayer::NetworkState::Empty };
    Vector<Ref<InbandTextTrackPrivateWiiU>> m_textTracks;
    int m_shownTextTrack { -1 };
#if ENABLE(MEDIA_SOURCE)
    RefPtr<MediaSourcePrivateWiiU> m_mediaSource;
    Media::SampleSink* m_sink { nullptr };
    MediaPlayer::ReadyState m_mediaSourceReady { MediaPlayer::ReadyState::HaveNothing };
    MediaPlayer::ReadyState m_reportedReady { MediaPlayer::ReadyState::HaveNothing };
    bool m_mediaSourceEnded { false };
    MediaPlayer::NetworkState m_mediaSourceError { MediaPlayer::NetworkState::Empty };
    mutable bool m_loadingProgressed { false };
    // A seek waits for the MediaSource to have its target buffered before the player hears of it.
    bool m_seekWaiting { false };
    unsigned m_seekGeneration { 0 };
    MediaTime m_seekTime;
#endif

#if ENABLE(WEB_AUDIO)
    std::unique_ptr<AudioSourceProviderWiiU> m_audioSourceProvider;
#endif
};

} // namespace WebCore

SPECIALIZE_TYPE_TRAITS_BEGIN(WebCore::MediaPlayerPrivateWiiU)
static bool isType(const WebCore::MediaPlayerPrivateInterface& player) { return player.mediaPlayerType() == WebCore::MediaPlayerType::WiiU; }
SPECIALIZE_TYPE_TRAITS_END()

#endif // ENABLE(VIDEO)
