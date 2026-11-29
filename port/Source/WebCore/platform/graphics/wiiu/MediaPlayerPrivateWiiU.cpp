#include "config.h"
#include "MediaPlayerPrivateWiiU.h"

#if ENABLE(VIDEO)

#include "AudioSourceProviderWiiU.h"
#include "CapabilitiesAnswer.h"
#include "ElementPlayer.h"
#include "GraphicsContext.h"
#include "HTMLMediaElement.h"
#include "InbandGenericCue.h"
#include "InbandTextTrackPrivate.h"
#include "InbandTextTrackPrivateClient.h"
#include "MediaCapabilitiesDecodingInfo.h"
#include "MediaDecodingConfiguration.h"
#include "MediaEngineConfigurationFactory.h"
#include "MediaStartsWiiU.h"
#include "ScreenOwner.h"
#include "SupportAnswer.h"
#include "VideoHoleWiiU.h"
#include <wtf/RunLoop.h>

#if ENABLE(MEDIA_SOURCE)
#include "MediaSourcePrivateWiiU.h"
#include "SampleSink.h"
#endif
#include <coreinit/debug.h>
#include <cstdlib>
#include <cstring>
#include <wtf/MainThread.h>
#include <wtf/MonotonicTime.h>
#include <wtf/NeverDestroyed.h>
#include <wtf/text/CString.h>
#include <wtf/text/StringToIntegerConversion.h>

namespace WebCore {

using Change = Media::ElementPlayer::Change;

static_assert(static_cast<int>(MediaPlayer::NetworkState::DecodeError) == static_cast<int>(Media::ElementPlayer::NetworkState::DecodeError));
static_assert(static_cast<int>(MediaPlayer::ReadyState::HaveEnoughData) == static_cast<int>(Media::ElementPlayer::ReadyState::HaveEnoughData));

// Pages ask about types in bursts, YouTube's player dozens of times on load, so only the first
// few get a log line.
static constexpr unsigned typesLogged = 16;
static constexpr Seconds pollInterval = 100_ms;

// One of the stream's own subtitles or captions tracks. WebVTT cue blocks go to WebCore's parser
// behind one header, and a Text track's cues stay open in WebCore until the player ends them.
class InbandTextTrackPrivateWiiU final : public InbandTextTrackPrivate {
public:
    static Ref<InbandTextTrackPrivateWiiU> create(const Media::TextTrack& track, Function<void()>&& modeChanged)
    {
        return adoptRef(*new InbandTextTrackPrivateWiiU(track, WTFMove(modeChanged)));
    }

    // Kept apart from MSE's audio and video ids, which count from 1.
    TrackID id() const final { return 1000 + m_track.id; }
    AtomString label() const final { return AtomString::fromUTF8(m_track.label.c_str()); }
    AtomString language() const final { return AtomString::fromUTF8(m_track.language.c_str()); }
    Kind kind() const final { return m_track.captions ? Kind::Captions : Kind::Subtitles; }
    bool isClosedCaptions() const final { return m_track.captions && m_track.format == Media::TextTrack::Format::Text; }
    bool isDefault() const final { return m_track.isDefault; }
    bool containsOnlyForcedSubtitles() const final { return m_track.forced; }
    void setMode(Mode mode) final
    {
        bool changed = mode != this->mode();
        InbandTextTrackPrivate::setMode(mode);
        if (changed && m_modeChanged)
            m_modeChanged();
    }

    const Media::TextTrack& track() const { return m_track; }
    void stopListening() { m_modeChanged = nullptr; }

    void addCue(const Media::TextCue& cue)
    {
        if (m_track.format == Media::TextTrack::Format::WebVtt) {
            if (!m_headerSent) {
                m_headerSent = true;
                parse(std::string("WEBVTT\n\n"));
            }
            parse(cue.block);
            return;
        }
        auto open = m_open.find(cue.id);
        if (open != m_open.end()) {
            Ref generic = open->value;
            m_open.remove(open);
            generic->setEndTime(MediaTime::createWithDouble(cue.end));
            generic->setStatus(GenericCueData::Status::Complete);
            notifyMainThreadClient([&](auto& client) {
                downcast<InbandTextTrackPrivateClient>(client).updateGenericCue(generic);
            });
            return;
        }
        Ref generic = InbandGenericCue::create();
        generic->setStartTime(MediaTime::createWithDouble(cue.start));
        generic->setEndTime(std::isinf(cue.end) ? MediaTime::positiveInfiniteTime() : MediaTime::createWithDouble(cue.end));
        generic->setContent(String::fromUTF8(cue.text.c_str()));
        generic->setAlign(GenericCueData::Alignment::Middle);
        generic->setSize(80);
        if (!std::isnan(cue.line))
            generic->setLine(cue.line);
        bool stillOpen = std::isinf(cue.end);
        generic->setStatus(stillOpen ? GenericCueData::Status::Partial : GenericCueData::Status::Complete);
        if (stillOpen)
            m_open.add(cue.id, generic.copyRef());
        notifyMainThreadClient([&](auto& client) {
            downcast<InbandTextTrackPrivateClient>(client).addGenericCue(generic);
        });
    }

private:
    InbandTextTrackPrivateWiiU(const Media::TextTrack& track, Function<void()>&& modeChanged)
        : InbandTextTrackPrivate(track.format == Media::TextTrack::Format::WebVtt ? CueFormat::WebVTT : CueFormat::Generic)
        , m_track(track)
        , m_modeChanged(WTFMove(modeChanged))
    {
    }

    void parse(const std::string& text)
    {
        auto bytes = std::span(reinterpret_cast<const uint8_t*>(text.data()), text.size());
        notifyMainThreadClient([&](auto& client) {
            downcast<InbandTextTrackPrivateClient>(client).parseWebVTTCueData(bytes);
        });
    }

    Media::TextTrack m_track;
    Function<void()> m_modeChanged;
    bool m_headerSent { false };
    HashMap<uint64_t, Ref<InbandGenericCue>> m_open;
};

static MediaElementPlayerFactory& elementPlayers()
{
    static NeverDestroyed<MediaElementPlayerFactory> factory;
    return factory;
}

static HashSet<MediaPlayerPrivateWiiU*>& livePlayers()
{
    static NeverDestroyed<HashSet<MediaPlayerPrivateWiiU*>> players;
    return players;
}

void setMediaElementPlayers(MediaElementPlayerFactory&& factory)
{
    elementPlayers() = WTFMove(factory);
    if (!elementPlayers())
        MediaPlayerPrivateWiiU::dropElementPlayers();
}

static double now()
{
    return MonotonicTime::now().secondsSinceEpoch().seconds();
}

static MediaTime mediaTime(double seconds)
{
    if (std::isnan(seconds))
        return MediaTime::invalidTime();
    if (std::isinf(seconds))
        return seconds > 0 ? MediaTime::positiveInfiniteTime() : MediaTime::negativeInfiniteTime();
    return MediaTime::createWithDouble(seconds);
}

static PlatformTimeRanges timeRanges(const std::vector<std::pair<double, double>>& ranges)
{
    PlatformTimeRanges out;
    for (auto& range : ranges)
        out.add(mediaTime(range.first), mediaTime(range.second));
    return out;
}

static MediaPlayer::SupportsType platformAnswer(Media::Support answer)
{
    switch (answer) {
    case Media::Support::Yes:
        return MediaPlayer::SupportsType::IsSupported;
    case Media::Support::Maybe:
        return MediaPlayer::SupportsType::MayBeSupported;
    case Media::Support::No:
        break;
    }
    return MediaPlayer::SupportsType::IsNotSupported;
}

static std::vector<std::string> codecList(const ContentType& type)
{
    std::vector<std::string> list;
    for (auto& codec : type.codecs())
        list.emplace_back(codec.trim(isASCIIWhitespace).utf8().data());
    return list;
}

static MediaPlayer::SupportsType mediaSourceAnswer(const ContentType& type)
{
    return platformAnswer(Media::mediaSourceAnswer(type.containerType().convertToASCIILowercase().utf8().data(), codecList(type)));
}

static ASCIILiteral answerName(MediaPlayer::SupportsType answer)
{
    switch (answer) {
    case MediaPlayer::SupportsType::IsSupported:
        return "supported"_s;
    case MediaPlayer::SupportsType::MayBeSupported:
        return "maybe supported"_s;
    case MediaPlayer::SupportsType::IsNotSupported:
        break;
    }
    return "not supported"_s;
}

class MediaPlayerFactoryWiiU final : public MediaPlayerFactory {
private:
    MediaPlayerEnums::MediaEngineIdentifier identifier() const final { return MediaPlayerEnums::MediaEngineIdentifier::WiiU; }

    Ref<MediaPlayerPrivateInterface> createMediaEnginePlayer(MediaPlayer* player) const final
    {
        return MediaPlayerPrivateWiiU::create(*player);
    }

    void getSupportedTypes(HashSet<String>& types) const final
    {
        if (!elementPlayers())
            return;
        for (auto& type : Media::supportedTypes(Media::hasDecoder, Media::hasDecoder))
            types.add(String::fromUTF8(type.c_str()));
    }

    MediaPlayer::SupportsType supportsTypeAndCodecs(const MediaEngineSupportParameters& parameters) const final
    {
        auto answer = MediaPlayer::SupportsType::IsNotSupported;
        if (!elementPlayers() || parameters.isMediaStream)
            answer = MediaPlayer::SupportsType::IsNotSupported;
        else if (parameters.isMediaSource)
            answer = mediaSourceAnswer(parameters.type);
        else
            answer = platformAnswer(Media::elementAnswer(parameters.type.containerType().convertToASCIILowercase().utf8().data(), codecList(parameters.type), Media::hasDecoder, Media::hasDecoder));

        static unsigned asked;
        if (!asked && elementPlayers())
            OSReport("media: FFmpeg decoders: mp3 %s, ac-3 %s, ec-3 %s, mpeg2 %s, opus %s, flac %s, vorbis %s\n",
                Media::hasDecoder(Media::AudioCodec::Mp3) ? "yes" : "no", Media::hasDecoder(Media::AudioCodec::Ac3) ? "yes" : "no",
                Media::hasDecoder(Media::AudioCodec::Eac3) ? "yes" : "no", Media::hasDecoder(Media::VideoCodec::Mpeg2) ? "yes" : "no",
                Media::hasDecoder(Media::AudioCodec::Opus) ? "yes" : "no", Media::hasDecoder(Media::AudioCodec::Flac) ? "yes" : "no",
                Media::hasDecoder(Media::AudioCodec::Vorbis) ? "yes" : "no");
        if (asked < typesLogged) {
            ++asked;
            if (!elementPlayers())
                OSReport("media: %s%s isn't supported, nothing plays yet\n", parameters.type.raw().utf8().data(),
                    parameters.isMediaSource ? " for MSE" : "");
            else
                OSReport("media: %s%s is %s\n", parameters.type.raw().utf8().data(), parameters.isMediaSource ? " for MSE" : "",
                    answerName(answer).characters());
        }
        return answer;
    }
};

// WEBKIT_SCREEN_GESTURE=0 in the environment lets every play() take the screen, a gesture behind it
// or not. The hand-off guard stays on; WEBKIT_SCREEN_GUARD=0 turns that off.
static bool screenNeedsGesture()
{
    static const bool on = [] {
        const char* value = getenv("WEBKIT_SCREEN_GESTURE");
        bool on = !value || strcmp(value, "0");
        OSReport("media: a play() with no gesture %s\n", on ? "takes the screen only from a paused video" : "takes the screen (WEBKIT_SCREEN_GESTURE=0)");
        return on;
    }();
    return on;
}

// The one <video> with the screen, the decoder and the hole, by the rule in ScreenOwner.h.
class VideoOwner {
public:
    using Ask = Media::ScreenOwner<MediaPlayerPrivateWiiU>::Ask;

    static MediaPlayerPrivateWiiU* current() { return screen().current(); }

    static bool take(MediaPlayerPrivateWiiU& player, Ask ask)
    {
        return screen().take(player, ask, now());
    }

    static void release(MediaPlayerPrivateWiiU& player)
    {
        if (!screen().release(player))
            return;
        if (player.m_elementPlayer)
            player.m_elementPlayer->park();
        if (videoHole() == player.m_element.get())
            setVideoHole(nullptr);
    }

private:
    static Media::ScreenOwner<MediaPlayerPrivateWiiU>& screen()
    {
        static NeverDestroyed<Media::ScreenOwner<MediaPlayerPrivateWiiU>> owner([](const std::string& line) {
            OSReport("media: %s\n", line.c_str());
        });
        static const bool guarded = [] {
            const char* value = getenv("WEBKIT_SCREEN_GUARD");
            bool on = !value || strcmp(value, "0");
            owner.get().setGuard(on);
            OSReport("media: the screen hand-off guard is %s\n", on ? "on, WEBKIT_SCREEN_GUARD=0 for off" : "off (WEBKIT_SCREEN_GUARD=0)");
            return on;
        }();
        (void)guarded;
        return owner;
    }
};

static Media::CapabilitiesStream capabilitiesStream(const String& contentType)
{
    ContentType type(contentType);
    return { type.containerType().convertToASCIILowercase().utf8().data(), codecList(type) };
}

// navigator.mediaCapabilities.decodingInfo answers from the same table as canPlayType, with the
// decoder's pixel rate for smooth. Nothing is supported until an element player is registered.
static void decodingInfo(MediaDecodingConfiguration&& configuration, MediaEngineConfigurationFactory::DecodingConfigurationCallback&& callback)
{
    Media::CapabilitiesRequest request;
    request.mediaSource = configuration.type == MediaDecodingType::MediaSource;
    if (configuration.video) {
        request.hasVideo = true;
        request.video = capabilitiesStream(configuration.video->contentType);
        request.width = configuration.video->width;
        request.height = configuration.video->height;
        request.framerate = configuration.video->framerate;
    }
    if (configuration.audio) {
        request.hasAudio = true;
        request.audio = capabilitiesStream(configuration.audio->contentType);
    }
    Media::CapabilitiesAnswer answer;
    if (elementPlayers() && configuration.type != MediaDecodingType::WebRTC)
        answer = Media::capabilitiesAnswer(request, Media::hasDecoder, Media::hasDecoder);
    static unsigned asked;
    if (asked < typesLogged) {
        ++asked;
        OSReport("media: capabilities for %s %ux%u at %.0f fps: supported %s, smooth %s, power efficient %s\n",
            request.mediaSource ? "MSE" : "a file", request.width, request.height, request.framerate,
            answer.supported ? "yes" : "no", answer.smooth ? "yes" : "no", answer.powerEfficient ? "yes" : "no");
    }
    MediaCapabilitiesDecodingInfo info;
    info.supported = answer.supported;
    info.smooth = answer.smooth;
    info.powerEfficient = answer.powerEfficient;
    info.configuration = WTFMove(configuration);
    callback(WTFMove(info));
}

void MediaPlayerPrivateWiiU::registerMediaEngine(MediaEngineRegistrar registrar)
{
    registrar(makeUnique<MediaPlayerFactoryWiiU>());
    // WebPage turns the setting off with WEBKIT_MEDIA_CAPABILITIES=0, so the factory is never asked.
    MediaEngineConfigurationFactory::installFactory({ decodingInfo, nullptr });
}

void MediaPlayerPrivateWiiU::dropElementPlayers()
{
    for (auto* player : livePlayers()) {
        VideoOwner::release(*player);
#if ENABLE(MEDIA_SOURCE)
        player->dropMediaSource();
#endif
        player->m_timer.stop();
        player->m_elementPlayer = nullptr;
        player->m_presenting = false;
    }
}

MediaPlayerPrivateWiiU::MediaPlayerPrivateWiiU(MediaPlayer& player)
    : m_player(player)
    , m_video(player.isVideoPlayer())
    , m_timer(*this, &MediaPlayerPrivateWiiU::update)
{
    // HTMLMediaElement is the only MediaPlayerClient that makes players, and it inherits it
    // privately, which only a C-style cast gets past.
    if (m_video)
        m_element = (HTMLMediaElement*)&player.client();
    livePlayers().add(this);
#if ENABLE(WEB_AUDIO)
    m_audioSourceProvider = AudioSourceProviderWiiU::create([this](std::shared_ptr<Media::AudioTap> tap) {
        if (m_elementPlayer)
            m_elementPlayer->setAudioTap(WTFMove(tap));
    });
#endif
}

MediaPlayerPrivateWiiU::~MediaPlayerPrivateWiiU()
{
    VideoOwner::release(*this);
#if ENABLE(MEDIA_SOURCE)
    dropMediaSource();
#endif
    livePlayers().remove(this);
    // WebCore can hold the tracks past the player.
    for (auto& track : m_textTracks)
        track->stopListening();
}

void MediaPlayerPrivateWiiU::load(const String& url)
{
    if (!makeElementPlayer()) {
        fail("a load with no element player");
        return;
    }
#if ENABLE(MEDIA_SOURCE)
    dropMediaSource();
#endif
    removeTextTracks();
    m_frameQuality.reset();
    m_url = url.utf8().toStdString();
    m_loadStarted = false;
    m_wasPaused = true;
    m_presenting = false;
    m_buffered = { };
    m_seekable = { };
    if (m_preload != MediaPlayer::Preload::None)
        startLoad();
    m_timer.startRepeating(pollInterval);
}

#if ENABLE(MEDIA_SOURCE)
// A video takes the screen as a plain load does, before the load, so the sink has a player behind
// it from the first append.
void MediaPlayerPrivateWiiU::load(const URL& url, const LoadOptions&, MediaSourcePrivateClient& client)
{
    if (!makeElementPlayer()) {
        fail("a load with no element player");
        return;
    }
    dropMediaSource();
    removeTextTracks();
    m_url = url.string().utf8().toStdString();
    m_loadStarted = true;
    m_wasPaused = true;
    m_presenting = false;
    m_buffered = { };
    m_seekable = { };
    if (m_video)
        VideoOwner::take(*this, VideoOwner::Ask::Load);
    m_sink = m_elementPlayer->loadSamples(m_url);
    if (!m_sink) {
        fail("an MSE load with no player that takes samples");
        return;
    }
    if (RefPtr mediaSource = dynamicDowncast<MediaSourcePrivateWiiU>(client.mediaSourcePrivate())) {
        mediaSource->setPlayer(this);
        m_mediaSource = WTFMove(mediaSource);
        client.reOpen();
    } else
        m_mediaSource = MediaSourcePrivateWiiU::open(client, *this);
    m_mediaSource->setSink(m_sink);
    OSReport("media: an MSE load for %s\n", m_video ? "a video" : "an audio element");
    m_timer.startRepeating(pollInterval);
}

bool MediaPlayerPrivateWiiU::supportsMediaSourceType(const ContentType& type)
{
    return elementPlayers() && mediaSourceAnswer(type) != MediaPlayer::SupportsType::IsNotSupported;
}

// The MediaSource outlives the element player, so its SourceBuffers let go of the sink first.
void MediaPlayerPrivateWiiU::dropMediaSource()
{
    if (m_mediaSource)
        m_mediaSource->setSink(nullptr);
    m_mediaSource = nullptr;
    m_sink = nullptr;
    m_mediaSourceReady = MediaPlayer::ReadyState::HaveNothing;
    m_reportedReady = MediaPlayer::ReadyState::HaveNothing;
    m_mediaSourceEnded = false;
    m_mediaSourceError = MediaPlayer::NetworkState::Empty;
    m_loadingProgressed = false;
    m_seekWaiting = false;
    ++m_seekGeneration;
}

void MediaPlayerPrivateWiiU::mediaSourceTracksChanged()
{
    if (RefPtr player = m_player.get()) {
        player->activeSourceBuffersChanged();
        player->characteristicChanged();
    }
}

void MediaPlayerPrivateWiiU::mediaSourceDurationChanged()
{
    if (!m_mediaSource)
        return;
    m_seekable = m_mediaSource->seekable();
    if (RefPtr player = m_player.get())
        player->durationChanged();
}

void MediaPlayerPrivateWiiU::mediaSourceBufferedChanged()
{
    if (!m_mediaSource)
        return;
    m_buffered = m_mediaSource->buffered();
    m_seekable = m_mediaSource->seekable();
    m_loadingProgressed = true;
}

void MediaPlayerPrivateWiiU::setMediaSourceReadyState(MediaPlayer::ReadyState state)
{
    m_mediaSourceReady = state;
    reportReadyState();
}

void MediaPlayerPrivateWiiU::reportReadyState()
{
    auto state = readyState();
    if (state == m_reportedReady)
        return;
    m_reportedReady = state;
    if (RefPtr player = m_player.get())
        player->readyStateChanged();
}

void MediaPlayerPrivateWiiU::mediaSourceFailed(MediaPlayer::NetworkState state)
{
    m_mediaSourceError = state;
    if (m_elementPlayer)
        m_elementPlayer->pause();
    if (RefPtr player = m_player.get())
        player->networkStateChanged();
}

void MediaPlayerPrivateWiiU::mediaSourceEnded(bool ended)
{
    if (!ended)
        m_mediaSourceError = MediaPlayer::NetworkState::Empty;
    if (m_mediaSourceEnded == ended)
        return;
    m_mediaSourceEnded = ended;
    if (RefPtr player = m_player.get())
        player->networkStateChanged();
}
#endif

void MediaPlayerPrivateWiiU::screenTaken()
{
    m_elementPlayer->takeScreen();
    setVideoHole(m_element.get());
#if ENABLE(MEDIA_SOURCE)
    if (m_mediaSource && m_sink)
        m_mediaSource->refeed(currentTime());
#endif
}

// The element player comes with the first load, with the tap a Web Audio node took before it.
// False when the app gives no player.
bool MediaPlayerPrivateWiiU::makeElementPlayer()
{
    if (m_elementPlayer)
        return true;
    if (!Media::makePlayer(m_elementPlayer, elementPlayers(), m_video))
        return false;
    if (m_rate != 1)
        m_elementPlayer->setRate(m_rate);
#if ENABLE(WEB_AUDIO)
    if (m_audioSourceProvider) {
        if (auto tap = m_audioSourceProvider->taken())
            m_elementPlayer->setAudioTap(WTFMove(tap));
    }
#endif
    return true;
}

// The first video to load while nobody has the screen takes it; the rest wait for play().
void MediaPlayerPrivateWiiU::startLoad()
{
    if (m_loadStarted || m_url.empty() || !m_elementPlayer)
        return;
    m_loadStarted = true;
    if (m_video)
        VideoOwner::take(*this, VideoOwner::Ask::Load);
    m_elementPlayer->setMetadataOnly(m_preload == MediaPlayer::Preload::MetaData);
    m_elementPlayer->load(m_url);
}

void MediaPlayerPrivateWiiU::cancelLoad()
{
    VideoOwner::release(*this);
#if ENABLE(MEDIA_SOURCE)
    dropMediaSource();
#endif
    if (m_elementPlayer)
        m_elementPlayer->cancel();
    removeTextTracks();
    m_loadStarted = false;
    m_url.clear();
}

void MediaPlayerPrivateWiiU::addTextTracks()
{
    RefPtr player = m_player.get();
    if (!player || !m_elementPlayer)
        return;
    for (auto& track : m_elementPlayer->textTracks()) {
        bool known = m_textTracks.containsIf([&](auto& made) { return made->track().id == track.id; });
        if (known)
            continue;
        Ref made = InbandTextTrackPrivateWiiU::create(track, [this] { textTrackModeChanged(); });
        m_textTracks.append(made.copyRef());
        OSReport("media: in-band %s track %d, %s, \"%s\" %s%s\n", track.captions ? "captions" : "subtitles", track.id,
            track.format == Media::TextTrack::Format::WebVtt ? "WebVTT" : "608", track.label.c_str(), track.language.c_str(),
            track.isDefault ? ", default" : "");
        player->addTextTrack(made.get());
    }
}

void MediaPlayerPrivateWiiU::removeTextTracks()
{
    auto tracks = std::exchange(m_textTracks, { });
    m_shownTextTrack = -1;
    RefPtr player = m_player.get();
    for (auto& track : tracks) {
        track->stopListening();
        if (player)
            player->removeTextTrack(track.get());
    }
}

// The first track showing, or else the first hidden one, which a page reading cues itself has.
void MediaPlayerPrivateWiiU::textTrackModeChanged()
{
    int shown = -1;
    for (auto mode : { InbandTextTrackPrivate::Mode::Showing, InbandTextTrackPrivate::Mode::Hidden }) {
        for (auto& track : m_textTracks) {
            if (shown < 0 && track->mode() == mode)
                shown = track->track().id;
        }
    }
    if (shown == m_shownTextTrack || !m_elementPlayer)
        return;
    m_shownTextTrack = shown;
    if (shown >= 0)
        OSReport("media: in-band text track %d picked\n", shown);
    else
        OSReport("media: no in-band text track picked\n");
    m_elementPlayer->showTextTrack(shown);
}

void MediaPlayerPrivateWiiU::prepareToPlay()
{
    startLoad();
    if (m_elementPlayer)
        m_elementPlayer->setMetadataOnly(false);
    if (m_video && m_elementPlayer && m_loadStarted)
        VideoOwner::take(*this, VideoOwner::Ask::Load);
}

void MediaPlayerPrivateWiiU::setPreload(MediaPlayer::Preload preload)
{
    m_preload = preload;
    if (preload == MediaPlayer::Preload::Auto && m_elementPlayer)
        m_elementPlayer->setMetadataOnly(false);
    if (preload != MediaPlayer::Preload::None)
        startLoad();
}

void MediaPlayerPrivateWiiU::play()
{
    if (!m_elementPlayer)
        return;
    startLoad();
    bool gesture = !screenNeedsGesture() || MediaStartsWiiU::gesture();
    if (m_video && !VideoOwner::take(*this, gesture ? VideoOwner::Ask::GesturePlay : VideoOwner::Ask::Play)) {
        if (!m_playRefused)
            OSReport("media: a video's play() didn't get the screen from the one that has it, it stays paused\n");
        m_playRefused = true;
        callOnMainThread([protectedThis = Ref { *this }] {
            protectedThis->update();
        });
        return;
    }
    m_elementPlayer->play();
}

void MediaPlayerPrivateWiiU::pause()
{
    if (m_elementPlayer)
        m_elementPlayer->pause();
}

bool MediaPlayerPrivateWiiU::paused() const
{
    return !m_elementPlayer || m_elementPlayer->state().paused;
}

FloatSize MediaPlayerPrivateWiiU::naturalSize() const
{
    if (!m_elementPlayer)
        return { };
    auto& state = m_elementPlayer->state();
    return { static_cast<float>(state.width), static_cast<float>(state.height) };
}

bool MediaPlayerPrivateWiiU::hasVideo() const
{
#if ENABLE(MEDIA_SOURCE)
    if (m_mediaSource)
        return m_mediaSource->hasVideo();
#endif
    return m_elementPlayer && m_elementPlayer->state().hasVideo;
}

bool MediaPlayerPrivateWiiU::hasAudio() const
{
#if ENABLE(MEDIA_SOURCE)
    if (m_mediaSource)
        return m_mediaSource->hasAudio();
#endif
    return m_elementPlayer && m_elementPlayer->state().hasAudio;
}

MediaTime MediaPlayerPrivateWiiU::duration() const
{
#if ENABLE(MEDIA_SOURCE)
    if (m_mediaSource)
        return m_mediaSource->duration();
#endif
    return m_elementPlayer ? mediaTime(m_elementPlayer->state().duration) : MediaTime::invalidTime();
}

// A MediaSource's ended player reads as at the duration, which WebCore checks for the end, since
// the last picture's time falls short of it.
MediaTime MediaPlayerPrivateWiiU::currentTime() const
{
#if ENABLE(MEDIA_SOURCE)
    if (m_mediaSource && m_seekWaiting)
        return m_seekTime;
    if (m_mediaSource && m_elementPlayer && m_elementPlayer->state().ended && m_mediaSource->duration().isFinite())
        return m_mediaSource->duration();
#endif
    return m_elementPlayer ? mediaTime(m_elementPlayer->currentTime(now())) : MediaTime::zeroTime();
}

bool MediaPlayerPrivateWiiU::timeIsProgressing() const
{
    if (!m_elementPlayer)
        return false;
    auto& state = m_elementPlayer->state();
    bool progressing = !state.paused && !state.seeking && state.ready >= Media::ElementPlayer::ReadyState::HaveFutureData;
#if ENABLE(MEDIA_SOURCE)
    if (m_mediaSource)
        return progressing && !m_seekWaiting && m_mediaSource->hasFutureTime(currentTime());
#endif
    return progressing;
}

// For a MediaSource the target waits until it's buffered, and then the player drops what it has
// queued before the SourceBuffers feed it from the sync sample at or before the target.
void MediaPlayerPrivateWiiU::seekToTarget(const SeekTarget& target)
{
    if (!m_elementPlayer)
        return;
#if ENABLE(MEDIA_SOURCE)
    if (m_mediaSource) {
        m_seekWaiting = true;
        m_seekTime = target.time;
        unsigned generation = ++m_seekGeneration;
        m_mediaSource->waitForTarget(target)->whenSettled(RunLoop::currentSingleton(),
            [weakThis = ThreadSafeWeakPtr { *this }, generation](auto&& result) {
                RefPtr protectedThis = weakThis.get();
                if (!protectedThis || generation != protectedThis->m_seekGeneration || !protectedThis->m_mediaSource)
                    return;
                protectedThis->m_seekWaiting = false;
                if (!result) {
                    OSReport("media: an MSE seek to %.3f s was dropped\n", protectedThis->m_seekTime.toDouble());
                    return;
                }
                protectedThis->m_seekTime = *result;
                if (protectedThis->m_elementPlayer)
                    protectedThis->m_elementPlayer->seek(result->toDouble());
                protectedThis->m_mediaSource->seekToTime(*result);
            });
        return;
    }
#endif
    m_elementPlayer->seek(target.time.toDouble());
}

bool MediaPlayerPrivateWiiU::seeking() const
{
#if ENABLE(MEDIA_SOURCE)
    if (m_seekWaiting)
        return true;
#endif
    return m_elementPlayer && m_elementPlayer->state().seeking;
}

void MediaPlayerPrivateWiiU::setRateDouble(double rate)
{
    if (rate == m_rate)
        return;
    m_rate = rate;
    if (m_elementPlayer)
        m_elementPlayer->setRate(rate);
}

double MediaPlayerPrivateWiiU::rate() const
{
    return m_elementPlayer ? m_elementPlayer->state().rate : 1;
}

void MediaPlayerPrivateWiiU::setVolumeDouble(double volume)
{
    if (m_elementPlayer)
        m_elementPlayer->setVolume(volume);
}

void MediaPlayerPrivateWiiU::setMuted(bool muted)
{
    if (m_elementPlayer)
        m_elementPlayer->setMuted(muted);
}

static bool frameQualityOn()
{
    static const bool on = [] {
        const char* value = getenv("MEDIA_QUALITY");
        return !value || strcmp(value, "0");
    }();
    return on;
}

std::optional<VideoPlaybackQualityMetrics> MediaPlayerPrivateWiiU::videoPlaybackQualityMetrics()
{
    if (!m_elementPlayer || !m_video || !frameQualityOn())
        return std::nullopt;
    auto& state = m_elementPlayer->state();
    m_frameQuality.observe(state.framesShown, state.framesDropped);
    auto counts = m_frameQuality.counts();
    VideoPlaybackQualityMetrics metrics;
    metrics.totalVideoFrames = counts.total;
    metrics.droppedVideoFrames = counts.dropped;
    metrics.corruptedVideoFrames = counts.corrupted;
    return metrics;
}

void MediaPlayerPrivateWiiU::logFrameQuality(unsigned shown, unsigned dropped, bool playing)
{
    if (!m_video || !frameQualityOn())
        return;
    m_frameQuality.observe(shown, dropped);
    if (!m_frameQuality.due(now(), playing))
        return;
    auto counts = m_frameQuality.counts();
    OSReport("media: quality shown %u dropped %u\n", counts.shown, counts.dropped);
}

bool MediaPlayerPrivateWiiU::hasHigherQuality() const
{
    return m_elementPlayer && m_elementPlayer->hasHigherQuality();
}

double MediaPlayerPrivateWiiU::maxRate() const
{
    return m_elementPlayer ? m_elementPlayer->state().maxRate : 0;
}

bool MediaPlayerPrivateWiiU::stepQualityUp()
{
    return m_elementPlayer && m_elementPlayer->stepQualityUp();
}

MediaPlayerPrivateWiiU::QualityChoices MediaPlayerPrivateWiiU::qualities() const
{
    QualityChoices out;
    if (!m_elementPlayer)
        return out;
    auto qualities = m_elementPlayer->qualities();
    for (auto& variant : qualities.variants)
        out.variants.push_back({ variant.name, variant.width, variant.height, variant.bandwidth, variant.frameRate });
    out.playing = qualities.playing;
    out.automatic = qualities.automatic;
    return out;
}

bool MediaPlayerPrivateWiiU::setQuality(int index)
{
    return m_elementPlayer && m_elementPlayer->setQuality(index);
}

MediaPlayerPrivateWiiU::AudioChoices MediaPlayerPrivateWiiU::audioTracks() const
{
    AudioChoices out;
    if (!m_elementPlayer)
        return out;
    auto audio = m_elementPlayer->audioTracks();
    for (auto& track : audio.tracks)
        out.tracks.push_back({ track.label, track.language });
    out.playing = audio.playing;
    return out;
}

bool MediaPlayerPrivateWiiU::setAudioTrack(int index)
{
    return m_elementPlayer && m_elementPlayer->setAudioTrack(index);
}

MediaPlayer::NetworkState MediaPlayerPrivateWiiU::networkState() const
{
    if (!m_elementPlayer)
        return m_failedState;
    auto state = static_cast<MediaPlayer::NetworkState>(m_elementPlayer->state().network);
#if ENABLE(MEDIA_SOURCE)
    // The page does the loading, so only an error comes from the player.
    if (m_mediaSource && state < MediaPlayer::NetworkState::FormatError && m_mediaSourceError != MediaPlayer::NetworkState::Empty)
        return m_mediaSourceError;
    if (m_mediaSource && state < MediaPlayer::NetworkState::FormatError)
        return m_mediaSourceEnded ? MediaPlayer::NetworkState::Loaded : MediaPlayer::NetworkState::Loading;
#endif
    return state;
}

MediaPlayer::ReadyState MediaPlayerPrivateWiiU::readyState() const
{
    if (!m_elementPlayer)
        return MediaPlayer::ReadyState::HaveNothing;
#if ENABLE(MEDIA_SOURCE)
    // A video without the screen reads as ready, so a play() reaches it and takes the screen.
    if (m_mediaSource) {
        bool held = !m_elementPlayer->state().presenting && (!m_video || VideoOwner::current() == this);
        if (held)
            return std::min(m_mediaSourceReady, MediaPlayer::ReadyState::HaveMetadata);
        return m_mediaSourceReady;
    }
#endif
    return static_cast<MediaPlayer::ReadyState>(m_elementPlayer->state().ready);
}

MediaTime MediaPlayerPrivateWiiU::minTimeSeekable() const
{
    return m_seekable.length() ? m_seekable.minimumBufferedTime() : MediaTime::zeroTime();
}

MediaTime MediaPlayerPrivateWiiU::maxTimeSeekable() const
{
    return m_seekable.length() ? m_seekable.maximumBufferedTime() : MediaTime::zeroTime();
}

bool MediaPlayerPrivateWiiU::didLoadingProgress() const
{
#if ENABLE(MEDIA_SOURCE)
    if (m_mediaSource)
        return std::exchange(m_loadingProgressed, false);
#endif
    return m_elementPlayer && m_elementPlayer->loadingProgressed();
}

void MediaPlayerPrivateWiiU::paint(GraphicsContext& context, const FloatRect& rect)
{
    if (!m_presenting || VideoOwner::current() != this || !m_element || videoHole() != m_element.get())
        return;
    context.clearRect(rect);
}

bool MediaPlayerPrivateWiiU::ended() const
{
    return m_elementPlayer && m_elementPlayer->state().ended;
}

MediaPlayer::MovieLoadType MediaPlayerPrivateWiiU::movieLoadType() const
{
    if (!m_elementPlayer)
        return MediaPlayer::MovieLoadType::Unknown;
#if ENABLE(MEDIA_SOURCE)
    if (m_mediaSource)
        return m_mediaSource->duration().isPositiveInfinite() ? MediaPlayer::MovieLoadType::LiveStream : MediaPlayer::MovieLoadType::Download;
#endif
    return std::isinf(m_elementPlayer->state().duration) ? MediaPlayer::MovieLoadType::LiveStream : MediaPlayer::MovieLoadType::Download;
}

#if ENABLE(WEB_AUDIO)
AudioSourceProvider* MediaPlayerPrivateWiiU::audioSourceProvider()
{
    return m_audioSourceProvider.get();
}
#endif

void MediaPlayerPrivateWiiU::yieldScreen()
{
    if (m_elementPlayer)
        m_elementPlayer->park();
    if (m_element && videoHole() == m_element.get())
        setVideoHole(nullptr);
    // The element hears it paused after the play() that took the screen has returned.
    callOnMainThread([protectedThis = Ref { *this }] {
        protectedThis->update();
    });
}

// Each callback can run the page's script, which can drop this player or load another URL.
void MediaPlayerPrivateWiiU::update()
{
    RefPtr player = m_player.get();
    if (!player || !m_elementPlayer)
        return;
    Ref protectedThis { *this };
#if ENABLE(WEB_AUDIO)
    if (m_audioSourceProvider)
        m_audioSourceProvider->update();
#endif
    unsigned changes = m_elementPlayer->poll(now());
    auto& state = m_elementPlayer->state();
    logFrameQuality(state.framesShown, state.framesDropped, !state.paused && state.presenting);
#if ENABLE(MEDIA_SOURCE)
    // The MediaSource has its own duration, ranges, tracks and ready state. A seek it's still waiting
    // on hasn't reached the player, so a seek landing now is an older one.
    if (m_mediaSource) {
        changes &= ~(Change::BufferedChanged | Change::SeekableChanged | Change::DurationChanged | Change::CharacteristicsChanged
            | Change::ReadyChanged);
        if (state.network < Media::ElementPlayer::NetworkState::FormatError)
            changes &= ~Change::NetworkChanged;
        if (m_seekWaiting)
            changes &= ~Change::Seeked;
    }
#endif
    if (changes & Change::BufferedChanged)
        m_buffered = timeRanges(state.buffered);
    if (changes & Change::SeekableChanged)
        m_seekable = timeRanges(state.seekable);
    MediaTime seekTarget = mediaTime(state.seekTarget);
#if ENABLE(MEDIA_SOURCE)
    if (m_mediaSource)
        seekTarget = m_seekTime;
#endif
    bool presenting = state.presenting && state.hasVideo;
    bool paused = state.paused;

    if (changes & Change::CharacteristicsChanged)
        player->characteristicChanged();
    if (changes & Change::SizeChanged)
        player->sizeChanged();
    if (changes & Change::DurationChanged)
        player->durationChanged();
    if (changes & Change::NetworkChanged)
        player->networkStateChanged();
    if (changes & Change::ReadyChanged)
        player->readyStateChanged();
    if (changes & Change::FirstPicture)
        player->firstVideoFrameAvailable();
    if (presenting != m_presenting) {
        m_presenting = presenting;
        player->repaint();
    }
    if (changes & Change::BufferedChanged)
        player->bufferedTimeRangesChanged();
    if (changes & Change::SeekableChanged)
        player->seekableTimeRangesChanged();
    if (changes & Change::TextTracksChanged)
        addTextTracks();
    if ((changes & Change::TextCuesReady) && m_elementPlayer) {
        for (auto& cue : m_elementPlayer->takeTextCues()) {
            for (auto& track : m_textTracks) {
                if (track->track().id == cue.track)
                    track->addCue(cue);
            }
        }
    }
    if (changes & Change::Seeked)
        player->seeked(seekTarget);
    if (changes & Change::TimeChanged)
        player->timeChanged();
    if (paused != m_wasPaused || (changes & Change::RateChanged)) {
        if (changes & Change::RateChanged)
            OSReport("media: playbackRate %.2f plays at %.2f, the most is %.2f\n", m_rate, state.rate, state.maxRate);
        m_wasPaused = paused;
        player->rateChanged();
    }
    // A play() that didn't get the screen left the player paused, which the element hears the same way.
    if ((changes & Change::PausedItself) || std::exchange(m_playRefused, false))
        player->playbackStateChanged();
#if ENABLE(MEDIA_SOURCE)
    if (m_mediaSource)
        reportReadyState();
    if (m_mediaSource && !m_mediaSourceEnded)
        m_mediaSource->traceState(currentTime().toDouble(), static_cast<int>(readyState()));
#endif
}

// MediaPlayer takes the state change after load() returns, as it does from every other engine.
void MediaPlayerPrivateWiiU::fail(const char* what)
{
    OSReport("media: %s, failed with a format error\n", what);
    callOnMainThread([protectedThis = Ref { *this }] {
        protectedThis->m_failedState = MediaPlayer::NetworkState::FormatError;
        if (RefPtr player = protectedThis->m_player.get())
            player->networkStateChanged();
    });
}

} // namespace WebCore

#endif // ENABLE(VIDEO)
