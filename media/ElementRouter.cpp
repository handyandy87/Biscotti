#include "ElementRouter.h"

#include "PlaybackRate.h"
#include "Router.h"

#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace Media {

namespace {

using PlayerState = Biscotti::Player::State;

double rangesEnd(const std::vector<std::pair<double, double>>& ranges)
{
    return ranges.empty() ? -1 : ranges.back().second;
}

bool sameDuration(double a, double b)
{
    if (std::isnan(a) || std::isnan(b))
        return std::isnan(a) && std::isnan(b);
    if (std::isinf(a) || std::isinf(b))
        return a == b;
    return std::fabs(a - b) < 1;
}

bool sameTracks(const std::vector<TrackInfo>& a, const std::vector<TrackInfo>& b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i].kind != b[i].kind || a[i].id != b[i].id || a[i].selected != b[i].selected || a[i].label != b[i].label
            || a[i].language != b[i].language)
            return false;
    }
    return true;
}

bool sameQualities(const std::vector<Biscotti::Player::Quality>& a, const std::vector<Biscotti::Player::Quality>& b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i].bandwidth != b[i].bandwidth || a[i].width != b[i].width || a[i].height != b[i].height
            || a[i].frameRate != b[i].frameRate || a[i].name != b[i].name)
            return false;
    }
    return true;
}

constexpr double kPollReportEvery = 10;

} // namespace

bool ElementHub::videoFrame(Present::VideoFrame& frame)
{
    std::lock_guard<std::mutex> locker(m_frameLock);
    return m_shown && m_shown->videoFrame(frame);
}

void ElementHub::show(Present::VideoSource* source)
{
    std::lock_guard<std::mutex> locker(m_frameLock);
    m_shown = source;
}

void ElementHub::hide(Present::VideoSource* source)
{
    std::lock_guard<std::mutex> locker(m_frameLock);
    if (m_shown == source)
        m_shown = nullptr;
}

bool ElementHub::admitAudio()
{
    std::lock_guard<std::mutex> locker(m_lock);
    if (m_audio >= kAudioElements)
        return false;
    ++m_audio;
    return true;
}

void ElementHub::releaseAudio()
{
    std::lock_guard<std::mutex> locker(m_lock);
    if (m_audio)
        --m_audio;
}

void ElementHub::add(Router& router)
{
    std::lock_guard<std::mutex> locker(m_lock);
    m_routers.insert(&router);
    if (!m_foreground)
        router.foregroundReleased();
}

void ElementHub::remove(Router& router)
{
    std::lock_guard<std::mutex> locker(m_lock);
    m_routers.erase(&router);
}

void ElementHub::foregroundReleased()
{
    std::lock_guard<std::mutex> locker(m_lock);
    m_foreground = false;
    for (auto* router : m_routers)
        router->foregroundReleased();
}

void ElementHub::foregroundAcquired()
{
    std::lock_guard<std::mutex> locker(m_lock);
    m_foreground = true;
    for (auto* router : m_routers)
        router->foregroundAcquired();
}

std::string ElementHub::pollDone(double now, double microseconds, bool changed)
{
    unsigned players;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        players = static_cast<unsigned>(m_routers.size());
    }
    std::lock_guard<std::mutex> locker(m_pollLock);
    if (m_pollStart < 0 || now < m_pollStart)
        m_pollStart = now;
    ++m_polls;
    if (changed)
        ++m_pollChanges;
    m_pollMicroseconds += microseconds;
    m_pollWorst = std::max(m_pollWorst, microseconds);
    double span = now - m_pollStart;
    if (span < kPollReportEvery)
        return std::string();
    char line[200];
    snprintf(line, sizeof line, "element polls: %u in %.1f s (%.0f a second) across %u players, %.0f us each, %.0f us worst, %u with changes",
        m_polls, span, m_polls / span, players, m_pollMicroseconds / m_polls, m_pollWorst, m_pollChanges);
    m_pollStart = now;
    m_polls = m_pollChanges = 0;
    m_pollMicroseconds = m_pollWorst = 0;
    return line;
}

ElementRouter::ElementRouter(std::unique_ptr<Router> router, bool video, ElementHub& hub, Log log)
    : m_router(std::move(router))
    , m_video(video)
    , m_hub(hub)
    , m_log(std::move(log))
{
    if (!video)
        m_router->setAudioOnly();
    if (const char* value = getenv("PLAYER_RATE"))
        m_holdOn = strcmp(value, "0") != 0;
    m_hub.add(*m_router);
}

ElementRouter::~ElementRouter()
{
    unloadRouter();
    m_hub.hide(m_router.get());
    m_hub.remove(*m_router);
    if (m_audioAdmitted)
        m_hub.releaseAudio();
}

void ElementRouter::log(const char* format, ...)
{
    if (!m_log)
        return;
    char line[256];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(line, sizeof(line), format, arguments);
    va_end(arguments);
    m_log(line);
}

// The Router's backend comes off while the screen still asks this Router for pictures, so its
// unload's wait for the screen's next call is over in a frame.
void ElementRouter::forgetStreamLists()
{
    m_qualities.clear();
    m_playingQuality = -1;
    m_autoQuality = true;
    m_higherQuality = false;
    m_audioTracks = AudioTracks { };
    m_audioIds.clear();
    m_backendTracks.clear();
    m_textTracks.clear();
    m_textCues.clear();
}

void ElementRouter::unloadRouter()
{
    m_samples.attach(nullptr);
    if (m_loaded)
        m_router->unload();
    m_loaded = false;
}

void ElementRouter::PushedSamples::attach(SampleSink* target)
{
    m_target = target;
    if (m_target && !std::isnan(m_duration))
        m_target->setDuration(m_duration);
}

void ElementRouter::PushedSamples::configure(const Track& track)
{
    if (m_target)
        m_target->configure(track);
}

void ElementRouter::PushedSamples::enqueue(uint32_t trackId, const Sample& sample, uint32_t timescale)
{
    if (m_target)
        m_target->enqueue(trackId, sample, timescale);
}

void ElementRouter::PushedSamples::flush(uint32_t trackId)
{
    if (m_target)
        m_target->flush(trackId);
}

bool ElementRouter::PushedSamples::readyForMore(uint32_t trackId)
{
    return m_target && m_target->readyForMore(trackId);
}

void ElementRouter::PushedSamples::whenReadyForMore(uint32_t trackId, std::function<void()> callback)
{
    if (m_target)
        m_target->whenReadyForMore(trackId, std::move(callback));
}

void ElementRouter::PushedSamples::endOfTrack(uint32_t trackId)
{
    if (m_target)
        m_target->endOfTrack(trackId);
}

void ElementRouter::PushedSamples::seekTo(double seconds)
{
    if (m_target)
        m_target->seekTo(seconds);
}

void ElementRouter::PushedSamples::setDuration(double seconds)
{
    m_duration = seconds;
    if (m_target)
        m_target->setDuration(seconds);
}

void ElementRouter::load(const std::string& url)
{
    if (!start(url, false))
        return;
    m_router->load(url, 0);
    m_loaded = true;
}

SampleSink* ElementRouter::loadSamples(const std::string& url)
{
    if (start(url, true))
        loadPushed(0);
    return &m_samples;
}

void ElementRouter::loadPushed(double at)
{
    SampleSink* sink = m_router->loadSamples(m_url);
    m_loaded = true;
    if (sink && at > 0)
        sink->seekTo(at);
    m_samples.attach(sink);
}

bool ElementRouter::start(const std::string& url, bool pushed)
{
    unloadRouter();
    forgetStreamLists();
    m_url = url;
    m_pushed = pushed;
    m_samples = PushedSamples();
    m_parked = false;
    m_parkedTime = 0;
    m_refused = false;
    m_paused = true;
    m_seeksSent = 0;
    m_seeking = false;
    m_seekLogged = false;
    m_lastTime = 0;
    m_advancing = false;
    m_hadMetadata = false;
    m_firstPictureSent = false;
    m_bufferedEnd = -1;
    m_progressEnd = -1;
    // What the element last heard of the states stays, so the next poll reports the new ones.
    State fresh;
    fresh.network = m_state.network;
    fresh.ready = m_state.ready;
    m_state = fresh;

    if (!m_video && !m_audioAdmitted) {
        m_audioAdmitted = m_hub.admitAudio();
        if (!m_audioAdmitted) {
            log("%u audio elements are loaded already, so this one's load fails", ElementHub::kAudioElements);
            m_refused = true;
            return false;
        }
    }
    if (m_video && !m_screen) {
        m_parked = true;
        log("a video waits for the screen before it loads");
        return false;
    }
    return true;
}

void ElementRouter::cancel()
{
    unloadRouter();
    forgetStreamLists();
    m_url.clear();
    m_pushed = false;
    m_parked = false;
    m_refused = false;
    m_paused = true;
    m_seeking = false;
    m_advancing = false;
    if (m_audioAdmitted) {
        m_hub.releaseAudio();
        m_audioAdmitted = false;
    }
}

void ElementRouter::setMetadataOnly(bool on)
{
    m_metadataOnly = on;
    m_router->setMetadataOnly(on);
}

void ElementRouter::play()
{
    m_paused = false;
    m_metadataOnly = false;
    m_state.paused = false;
    m_state.ended = false;
    if (m_loaded && !held())
        m_router->play();
}

void ElementRouter::pause()
{
    m_paused = true;
    m_state.paused = true;
    m_advancing = false;
    if (m_loaded)
        m_router->pause();
}

void ElementRouter::seek(double seconds)
{
    m_metadataOnly = false;
    ++m_seeksSent;
    m_seeking = true;
    // A NaN reads as the start, which std::max would pass on.
    m_seekTarget = seconds > 0 ? seconds : 0.0;
    m_seekAskedAt = -1;
    m_seekLogged = false;
    m_state.seeking = true;
    m_state.seekTarget = m_seekTarget;
    m_state.ended = false;
    if (m_loaded)
        m_router->seek(m_seekTarget);
    else if (m_parked)
        m_parkedTime = m_seekTarget;
}

void ElementRouter::setVolume(double volume)
{
    m_router->setVolume(volume);
}

// Rate 0 holds the media where it is and leaves the element playing, so the page's paused stays
// false. The backend is paused and never told 0, which it would play at 1.
void ElementRouter::setRate(double rate)
{
    bool wasHeld = held();
    m_rate = rate;
    if (held()) {
        if (!wasHeld)
            log("rate 0 holds the media where it is");
        if (m_loaded && !m_paused)
            m_router->pause();
        return;
    }
    m_router->setRate(rate);
    if (wasHeld) {
        log("rate %.2f plays on from where it was held", rate);
        if (m_loaded && !m_paused)
            m_router->play();
    }
}

void ElementRouter::setMuted(bool muted)
{
    m_router->setMuted(muted);
}

void ElementRouter::setAudioTap(std::shared_ptr<AudioTap> tap)
{
    m_router->setAudioTap(std::move(tap));
}

void ElementRouter::takeScreen()
{
    if (m_screen)
        return;
    m_screen = true;
    m_hub.show(m_router.get());
    if (!m_parked)
        return;
    m_parked = false;
    log("a video took the screen, loading at %.1f s", m_parkedTime);
    if (m_pushed)
        loadPushed(m_parkedTime);
    else {
        m_router->load(m_url, m_parkedTime);
        m_loaded = true;
    }
    // The seeks so far went into where it starts.
    m_seeksSent = 0;
    if (!m_paused && !held())
        m_router->play();
}

void ElementRouter::park()
{
    if (!m_screen)
        return;
    double at = m_seeking ? m_seekTarget : m_lastTime;
    if (m_loaded) {
        unloadRouter();
        m_parked = !m_url.empty();
        m_parkedTime = at;
    }
    m_hub.hide(m_router.get());
    m_screen = false;
    m_advancing = false;
    if (!m_paused) {
        m_paused = true;
        m_state.paused = true;
        m_pending |= PausedItself;
    }
    if (m_parked)
        log("a video gave the screen up at %.1f s", at);
}

double ElementRouter::currentTime(double now) const
{
    if (m_seeking)
        return m_seekTarget;
    if (m_parked)
        return m_parkedTime;
    double time = m_lastTime;
    if (m_advancing && !m_paused)
        time += std::max(now - m_lastPoll, 0.0) * m_state.rate;
    if (std::isfinite(m_state.duration) && m_state.duration > 0)
        time = std::min(time, m_state.duration);
    return std::max(time, 0.0);
}

bool ElementRouter::loadingProgressed()
{
    double end = rangesEnd(m_state.buffered);
    bool moved = end > m_progressEnd + 0.01;
    m_progressEnd = end;
    return moved;
}

ElementPlayer::State ElementRouter::fromRouter(double now, unsigned& changes)
{
    State next = m_state;
    Media::Status status = m_router->mediaStatus();
    // The Router paused it coming back from HOME. One held at rate 0 still reads playing.
    if (status.homePauses > m_homePauses && !m_paused && !held()) {
        m_paused = true;
        changes |= PausedItself;
    }
    m_homePauses = status.homePauses;
    bool durationKnown = std::isinf(status.duration) || status.duration > 0;
    next.duration = durationKnown ? status.duration : NAN;
    // An <audio> element has no picture, whatever its file has, so videoWidth reads 0.
    next.hasVideo = m_video && status.hasVideo;
    next.hasAudio = status.hasAudio;
    next.presenting = status.presenting;
    if (m_video && status.videoWidth && status.videoHeight) {
        next.width = status.videoWidth;
        next.height = status.videoHeight;
    }
    next.buffered = status.buffered;
    next.seekable = status.seekable;
    next.rate = status.rate;
    next.maxRate = status.maxRate;
    next.framesShown = status.framesShown;
    next.framesDropped = status.framesDropped;
    if (!sameQualities(m_qualities, status.qualities))
        m_qualities = status.qualities;
    m_playingQuality = status.quality;
    m_autoQuality = status.autoQuality;
    m_higherQuality = nextQualityUp(m_qualities, m_playingQuality) >= 0;
    // The list nearly never changes, so a poll that finds the one it has leaves the audio vectors alone.
    auto tracks = m_router->tracks();
    if (!sameTracks(tracks, m_backendTracks)) {
        m_audioTracks = AudioTracks { };
        m_audioIds.clear();
        for (auto& track : tracks) {
            if (track.kind != TrackType::Audio)
                continue;
            if (track.selected)
                m_audioTracks.playing = static_cast<int>(m_audioIds.size());
            m_audioTracks.tracks.push_back({ track.label, track.language });
            m_audioIds.push_back(track.id);
        }
        m_backendTracks = std::move(tracks);
    }
    auto textTracks = m_router->textTracks();
    if (textTracks != m_textTracks) {
        m_textTracks = std::move(textTracks);
        changes |= TextTracksChanged;
    }
    auto cues = m_router->takeTextCues();
    if (!cues.empty()) {
        m_textCues.insert(m_textCues.end(), std::make_move_iterator(cues.begin()), std::make_move_iterator(cues.end()));
        changes |= TextCuesReady;
    }

    ReadyState before = status.presenting ? ReadyState::HaveCurrentData
        : durationKnown                   ? ReadyState::HaveMetadata
                                          : ReadyState::HaveNothing;
    switch (status.state) {
    case PlayerState::Idle:
        next.ready = ReadyState::HaveNothing;
        next.network = NetworkState::Empty;
        break;
    case PlayerState::Loading:
    case PlayerState::Buffering:
        next.ready = before;
        next.network = NetworkState::Loading;
        break;
    case PlayerState::Ready:
    case PlayerState::Paused:
    case PlayerState::Playing:
        next.ready = status.presenting ? ReadyState::HaveEnoughData : before;
        next.network = status.state == PlayerState::Playing ? NetworkState::Loading : NetworkState::Idle;
        break;
    case PlayerState::Ended:
        next.ready = ReadyState::HaveEnoughData;
        next.network = NetworkState::Idle;
        break;
    case PlayerState::Error:
        if (status.error.status)
            next.network = NetworkState::NetworkError;
        else
            next.network = m_hadMetadata ? NetworkState::DecodeError : NetworkState::FormatError;
        if (m_state.network != next.network)
            log("a load failed: %s", status.error.message.c_str());
        break;
    }
    m_hadMetadata = m_hadMetadata || next.ready >= ReadyState::HaveMetadata;

    bool ended = status.state == PlayerState::Ended;
    if (ended && !m_state.ended) {
        m_paused = true;
        changes |= TimeChanged;
    }
    next.ended = ended && !m_seeking;

    if (m_seeking) {
        if (m_seekAskedAt < 0)
            m_seekAskedAt = now;
        if (status.seekGeneration >= m_seeksSent || status.state == PlayerState::Error) {
            m_seeking = false;
            changes |= Seeked | TimeChanged;
        } else if (!m_seekLogged && now - m_seekAskedAt >= kSeekStuck) {
            m_seekLogged = true;
            log("a seek to %.1f s hasn't landed after %.0f s", m_seekTarget, kSeekStuck);
        }
    }
    if (!m_seeking)
        m_lastTime = status.currentTime;
    m_lastPoll = now;
    m_advancing = status.state == PlayerState::Playing && !m_paused;
    return next;
}

bool ElementRouter::stepQualityUp()
{
    int next = nextQualityUp(m_qualities, m_playingQuality);
    if (next < 0 || !m_loaded) {
        log("HQ: nothing above variant %d of %zu", m_playingQuality, m_qualities.size());
        return false;
    }
    log("HQ: variant %d to %d of %zu, %ux%u at %u bps", m_playingQuality, next, m_qualities.size(), m_qualities[next].width,
        m_qualities[next].height, m_qualities[next].bandwidth);
    m_router->setQuality(next);
    m_playingQuality = next;
    m_higherQuality = nextQualityUp(m_qualities, next) >= 0;
    return true;
}

std::vector<TextCue> ElementRouter::takeTextCues()
{
    std::vector<TextCue> out;
    out.swap(m_textCues);
    return out;
}

void ElementRouter::showTextTrack(int id)
{
    m_router->showTextTrack(id);
}

ElementPlayer::Qualities ElementRouter::qualities() const
{
    Qualities out;
    if (m_qualities.size() < 2)
        return out;
    for (auto& quality : m_qualities)
        out.variants.push_back({ quality.name, quality.width, quality.height, quality.bandwidth, quality.frameRate });
    out.playing = m_playingQuality;
    out.automatic = m_autoQuality;
    return out;
}

bool ElementRouter::setQuality(int index)
{
    if (!m_loaded || m_qualities.size() < 2 || index >= static_cast<int>(m_qualities.size()))
        return false;
    if (index < 0) {
        log("quality: the player picks again, variant %d playing of %zu", m_playingQuality, m_qualities.size());
        if (!m_router->setQuality(-1)) {
            log("quality: the player took no pick");
            return false;
        }
        m_autoQuality = true;
        return true;
    }
    log("quality: variant %d to %d of %zu, %ux%u at %u bps", m_playingQuality, index, m_qualities.size(), m_qualities[index].width,
        m_qualities[index].height, m_qualities[index].bandwidth);
    if (!m_router->setQuality(index)) {
        log("quality: the player took no pick");
        return false;
    }
    m_playingQuality = index;
    m_autoQuality = false;
    m_higherQuality = nextQualityUp(m_qualities, index) >= 0;
    return true;
}

ElementPlayer::AudioTracks ElementRouter::audioTracks() const
{
    return m_audioTracks.tracks.size() < 2 ? AudioTracks { } : m_audioTracks;
}

bool ElementRouter::setAudioTrack(int index)
{
    auto& tracks = m_audioTracks.tracks;
    if (!m_loaded || tracks.size() < 2 || index < 0 || index >= static_cast<int>(tracks.size()))
        return false;
    log("audio: track %d to %d of %zu, %s (%s)", m_audioTracks.playing, index, tracks.size(),
        tracks[index].label.empty() ? "no name" : tracks[index].label.c_str(), tracks[index].language.empty() ? "no language" : tracks[index].language.c_str());
    m_router->selectTrack(TrackType::Audio, m_audioIds[index]);
    m_audioTracks.playing = index;
    // The next poll reads the list again, which is what it did before it kept one.
    m_backendTracks.clear();
    return true;
}

unsigned ElementRouter::poll(double now)
{
    auto started = std::chrono::steady_clock::now();
    unsigned changes = pollState(now);
    double microseconds = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - started).count();
    std::string line = m_hub.pollDone(now, microseconds, changes != 0);
    if (!line.empty())
        log("%s", line.c_str());
    return changes;
}

unsigned ElementRouter::pollState(double now)
{
    unsigned changes = m_pending;
    m_pending = 0;
    State next = m_state;
    if (m_refused) {
        next.network = NetworkState::FormatError;
        next.ready = ReadyState::HaveNothing;
    } else if (m_parked) {
        next.network = NetworkState::Idle;
        next.ready = ReadyState::HaveEnoughData;
        next.presenting = false;
        if (m_seeking) {
            m_seeking = false;
            changes |= Seeked | TimeChanged;
        }
        m_lastTime = m_parkedTime;
        m_lastPoll = now;
        m_advancing = false;
    } else if (m_loaded)
        next = fromRouter(now, changes);
    else
        next = State();
    // Parked or with nothing loaded, the rate is the page's, under the last load's cap.
    if (m_refused || m_parked || !m_loaded)
        next.rate = rateToPlay(m_rate, next.maxRate);
    if (held())
        next.rate = 0;
    next.paused = m_paused;
    next.seeking = m_seeking;
    next.seekTarget = m_seekTarget;

    if (next.network != m_state.network)
        changes |= NetworkChanged;
    if (next.ready != m_state.ready)
        changes |= ReadyChanged;
    if (!sameDuration(next.duration, m_state.duration))
        changes |= DurationChanged;
    if (next.width != m_state.width || next.height != m_state.height)
        changes |= SizeChanged;
    if (next.hasVideo != m_state.hasVideo || next.hasAudio != m_state.hasAudio)
        changes |= CharacteristicsChanged;
    if (next.presenting && next.hasVideo && !m_firstPictureSent) {
        m_firstPictureSent = true;
        changes |= FirstPicture;
    }
    double end = rangesEnd(next.buffered);
    if (next.buffered.size() != m_state.buffered.size() || std::fabs(end - m_bufferedEnd) >= 0.5) {
        m_bufferedEnd = end;
        changes |= BufferedChanged;
    }
    if (next.seekable != m_state.seekable)
        changes |= SeekableChanged;
    if (next.rate != m_state.rate || next.maxRate != m_state.maxRate)
        changes |= RateChanged;
    if (m_advancing && now - m_lastTimeChanged >= kTimeChangedEvery)
        changes |= TimeChanged;
    if (changes & TimeChanged)
        m_lastTimeChanged = now;
    m_state = std::move(next);
    return changes;
}

} // namespace Media
