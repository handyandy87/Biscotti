// The routing in Router.h.

#include "Router.h"

#include "PlaybackRate.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <map>

namespace Media {

namespace {

// Same as the HLS stream's: tries for a playlist that doesn't answer or answers 5xx, and how much
// of a failed answer the page gets.
constexpr int kTries = 3;
constexpr size_t kBodyKept = 4096;
// The same thread the HLS stream gets, since the fetcher does TLS on it.
constexpr size_t kStackSize = 512 * 1024;
// How long unload waits for the screen to let go of a backend's last picture. The screen asks
// every frame while the app has the foreground.
constexpr auto kScreenWait = std::chrono::milliseconds(100);

bool isHlsUrl(const std::string& url)
{
    std::string path = url.substr(0, url.find_first_of("?#"));
    const std::string extension = ".m3u8";
    if (path.size() < extension.size())
        return false;
    return std::equal(extension.begin(), extension.end(), path.end() - extension.size(), [](char a, char b) {
        return a == std::tolower(static_cast<unsigned char>(b));
    });
}

// The URL's path, for the log: no scheme, host, query or fragment.
std::string pathOf(const std::string& url)
{
    std::string path = url.substr(0, url.find_first_of("?#"));
    size_t scheme = path.find("://");
    if (scheme != std::string::npos) {
        size_t slash = path.find('/', scheme + 3);
        path = slash == std::string::npos ? "/" : path.substr(slash);
    }
    return path;
}

// Why a probe went the way it did, for the log.
const char* reasonFor(const Probe& probe)
{
    if (!probe.hls)
        return "not HLS";
    if (probe.live)
        return "live playlist, avc1";
    if (probe.playlist.ended)
        return "ENDLIST";
    if (probe.playlist.event)
        return "EVENT playlist";
    return "live playlist without avc1";
}

// Each variant URI in a master with the CODECS its EXT-X-STREAM-INF lists, since Hls::Variant
// doesn't keep them. URIs get resolved the way parseMaster resolves them, so they match its
// variants.
std::map<std::string, std::string> codecsByUri(const std::string& text, const std::string& url)
{
    std::map<std::string, std::string> out;
    std::string codecs;
    bool pending = false;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos)
            end = text.size();
        std::string line = text.substr(start, end - start);
        start = end + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t'))
            line.pop_back();
        line.erase(0, std::min(line.size(), line.find_first_not_of(" \t")));
        if (line.empty())
            continue;
        if (!line.compare(0, 18, "#EXT-X-STREAM-INF:")) {
            size_t at = line.find("CODECS=\"");
            codecs = at == std::string::npos ? std::string() : line.substr(at + 8, line.find('"', at + 8) - at - 8);
            pending = true;
        } else if (line[0] != '#' && pending) {
            out.emplace(Hls::resolve(url, line), codecs);
            pending = false;
        }
    }
    return out;
}

} // namespace

Router::Router(std::unique_ptr<Fetcher> fetcher, Factory live, Factory vod, Log log)
    : m_fetcher(std::move(fetcher))
    , m_liveFactory(std::move(live))
    , m_vodFactory(std::move(vod))
    , m_log(std::move(log))
    , m_screenWake(&ScreenWake::shared())
{
    const char* homePause = getenv("PLAYER_HOME_PAUSE");
    m_homePause = !homePause || strcmp(homePause, "0");
    const char* homeRewind = getenv("PLAYER_HOME_REWIND");
    m_homeRewind = homeRewind && !strcmp(homeRewind, "1");
    const char* separateAudio = getenv("HLS_ALT_AUDIO");
    m_separateAudio = !separateAudio || strcmp(separateAudio, "0");
    const char* aes128 = getenv("HLS_AES128");
    m_aes128 = !aes128 || strcmp(aes128, "0");
}

Router::~Router()
{
    stopProbe();
    dropBackend();
    reportState(State::Idle);
}

void Router::load(const std::string& url, double startTime)
{
    stopProbe();
    dropBackend();
    reportState(State::Idle);
    m_route = Route::None;
    m_state = State::Loading;
    m_url = url;
    m_startTime = std::max(startTime, 0.0);
    m_paused = true;
    m_quality = -1;
    m_error = { };
    m_earlySeeks = 0;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_stop = false;
        m_probeDone = false;
    }
    if (!m_thread.start(kStackSize, [this, url] { probe(url); }, placed("PROBE"), "Media probe")) {
        m_state = State::Error;
        m_error.url = url;
        m_error.message = "the probe thread didn't start";
    }
}

void Router::unload()
{
    stopProbe();
    dropBackend();
    reportState(State::Idle);
    m_route = Route::None;
    m_state = State::Idle;
    m_url.clear();
    m_startTime = 0;
    m_paused = true;
    m_quality = -1;
    m_error = { };
    m_earlySeeks = 0;
}

SampleSink* Router::loadSamples(const std::string& url)
{
    unload();
    m_url = url;
    m_state = State::Loading;
    auto backend = m_vodFactory ? m_vodFactory() : nullptr;
    SampleSink* sink = nullptr;
    if (backend) {
        backend->setVolume(m_volume);
        backend->setMuted(m_muted);
        backend->setRate(m_rate);
        if (m_tap)
            backend->setAudioTap(m_tap);
        sink = backend->loadSamples(url);
    }
    if (!sink) {
        m_state = State::Error;
        m_error = { 0, url, "", backend ? "the VOD backend doesn't take pushed samples" : "no VOD backend" };
        log("router: " + pathOf(url) + " -> failed (" + m_error.message + ")");
        return nullptr;
    }
    log("router: " + pathOf(url) + " -> vod (pushed samples)");
    m_route = Route::Vod;
    install(std::move(backend));
    return sink;
}

void Router::play()
{
    takeProbe();
    m_paused = false;
    m_metadataOnly = false;
    if (m_backend)
        m_backend->play();
    else
        reportState(m_state);
}

void Router::pause()
{
    takeProbe();
    m_paused = true;
    if (m_backend)
        m_backend->pause();
    reportState(State::Paused);
}

void Router::seek(double seconds)
{
    takeProbe();
    // A NaN reads as the start, which std::max would pass on.
    if (!(seconds > 0))
        seconds = 0;
    m_metadataOnly = false;
    if (m_backend) {
        m_backend->seek(seconds);
        if (m_screenWake)
            m_screenWake->report(this, VideoState::Seeking);
        return;
    }
    ++m_earlySeeks;
    if (m_state == State::Loading)
        m_startTime = seconds;
}

bool Router::setQuality(int index)
{
    takeProbe();
    // A pick before the backend exists is kept for its load.
    if (!m_backend) {
        m_quality = index;
        return true;
    }
    if (!m_backend->setQuality(index))
        return false;
    m_quality = index;
    return true;
}

void Router::setVolume(double volume)
{
    takeProbe();
    m_volume = volume;
    if (m_backend)
        m_backend->setVolume(volume);
}

void Router::setMuted(bool muted)
{
    takeProbe();
    m_muted = muted;
    if (m_backend)
        m_backend->setMuted(muted);
}

void Router::setRate(double rate)
{
    takeProbe();
    m_rate = rate;
    if (m_backend)
        m_backend->setRate(rate);
}

void Router::setMetadataOnly(bool on)
{
    takeProbe();
    m_metadataOnly = on;
    if (m_backend)
        m_backend->setMetadataOnly(on);
}

void Router::setAudioTap(std::shared_ptr<AudioTap> tap)
{
    takeProbe();
    m_tap = tap;
    if (m_backend)
        m_backend->setAudioTap(std::move(tap));
}

Biscotti::Player::Status Router::status()
{
    takeProbe();
    Status status = m_backend ? m_backend->status() : ownStatus();
    reportState(status.state);
    if (m_screenWake)
        m_screenWake->progress(this, status.currentTime);
    return status;
}

Media::Status Router::mediaStatus()
{
    takeProbe();
    Media::Status status;
    if (!m_backend) {
        static_cast<Biscotti::Player::Status&>(status) = ownStatus();
        // A seek before the backend lands with its first picture, or at once without a load.
        status.seekGeneration = m_state == State::Loading ? 0 : m_earlySeeks;
        // Nothing caps the rate before the backend says what the media plays at.
        status.maxRate = kFastestRate;
        status.rate = rateToPlay(m_rate, kFastestRate);
        status.homePauses = m_homePauses;
        return status;
    }
    status = m_backend->mediaStatus();
    status.homePauses = m_homePauses;
    reportState(status.state);
    if (m_screenWake)
        m_screenWake->progress(this, status.currentTime);
    bool settled = status.presenting || status.state == State::Error || status.state == State::Ended
        || status.state == State::Idle;
    if (settled)
        status.seekGeneration += m_earlySeeks;
    return status;
}

std::vector<TrackInfo> Router::tracks()
{
    takeProbe();
    return m_backend ? m_backend->tracks() : std::vector<TrackInfo>();
}

void Router::selectTrack(TrackType kind, int id)
{
    takeProbe();
    if (m_backend)
        m_backend->selectTrack(kind, id);
}

std::vector<TextTrack> Router::textTracks()
{
    takeProbe();
    return m_backend ? m_backend->textTracks() : std::vector<TextTrack>();
}

std::vector<TextCue> Router::takeTextCues()
{
    takeProbe();
    return m_backend ? m_backend->takeTextCues() : std::vector<TextCue>();
}

void Router::showTextTrack(int id)
{
    takeProbe();
    m_textTrack = id;
    if (m_backend)
        m_backend->showTextTrack(id);
}

Biscotti::Player::Features Router::features()
{
    Features features;
    features.live = static_cast<bool>(m_liveFactory);
    features.vod = static_cast<bool>(m_vodFactory);
    features.seek = features.vod;
    features.quality = features.live || features.vod;
    // Live goes to StreamPlayer, which follows stitched ads.
    features.ads = features.live;
    // StreamPlayer and FfmpegBackend both read 608 out of H.264.
    features.captions = features.live || features.vod;
    return features;
}

Router::Route Router::route()
{
    takeProbe();
    return m_route;
}

bool Router::videoFrame(Present::VideoFrame& frame)
{
    std::lock_guard<std::mutex> locker(m_frameLock);
    ++m_frameCalls;
    m_frameCalled.notify_all();
    if (!m_backend)
        return false;
    bool shown = m_backend->videoFrame(frame);
    m_shown |= shown;
    return shown;
}

void Router::foregroundReleased()
{
    std::lock_guard<std::mutex> locker(m_frameLock);
    m_foreground = false;
    m_homeStopped = m_homePause && m_backend && m_route == Route::Vod;
    if (m_backend)
        m_backend->foregroundReleased();
    if (m_screenWake)
        m_screenWake->pauseActive(this);
}

void Router::foregroundAcquired()
{
    std::lock_guard<std::mutex> locker(m_frameLock);
    m_foreground = true;
    if (m_backend)
        m_backend->foregroundAcquired();
    if (!std::exchange(m_homeStopped, false) || !m_backend)
        return;
    m_paused = true;
    m_backend->pause();
    ++m_homePauses;
    if (m_homeRewind) {
        m_backend->seek(0);
        reportState(State::Paused);
        log("router: back from HOME, paused at 0:00");
        return;
    }
    // No seek: the backend decodes again from the last keyframe once it has the decoder back, and
    // the page never sees a position the video wasn't at.
    char line[80];
    snprintf(line, sizeof(line), "router: back from HOME, paused at %.1f s", m_backend->status().currentTime);
    reportState(State::Paused);
    log(line);
}

void Router::setScreenWake(ScreenWake* wake)
{
    reportState(State::Idle);
    m_screenWake = wake;
}

// The stock browser's video states. A video under HOME counts as paused.
void Router::reportState(State state)
{
    if (!m_screenWake)
        return;
    if (!m_foreground && (state == State::Playing || state == State::Buffering))
        state = State::Paused;
    if (m_audioOnly)
        m_screenWake->markAudio(this);
    switch (state) {
    case State::Loading:
        if (m_paused)
            m_screenWake->forget(this);
        else
            m_screenWake->report(this, VideoState::Preparing);
        break;
    case State::Playing:
        m_screenWake->report(this, VideoState::Playing);
        break;
    case State::Buffering:
        m_screenWake->report(this, VideoState::Buffering);
        break;
    case State::Paused:
        m_screenWake->report(this, VideoState::Paused);
        break;
    case State::Ended:
        m_screenWake->report(this, VideoState::Ended);
        break;
    case State::Error:
        m_screenWake->report(this, VideoState::Failed);
        break;
    case State::Idle:
    case State::Ready:
        m_screenWake->forget(this);
        break;
    }
}

void Router::log(const std::string& line)
{
    if (m_log)
        m_log(line);
}

Biscotti::Player::Status Router::ownStatus() const
{
    Status status;
    status.state = m_state;
    status.paused = m_paused;
    status.currentTime = m_startTime;
    status.quality = -1;
    status.autoQuality = m_quality < 0;
    status.volume = m_volume;
    status.muted = m_muted;
    status.error = m_error;
    return status;
}

void Router::probe(std::string url)
{
    Probe probe;
    Error error;
    bool ok = true;
    if (isHlsUrl(url))
        ok = probeHls(url, probe, error);
    std::lock_guard<std::mutex> locker(m_lock);
    if (m_stop)
        return;
    m_probeDone = true;
    m_probeOk = ok;
    m_probe = std::move(probe);
    m_probeError = std::move(error);
}

bool Router::probeHls(const std::string& url, Probe& probe, Error& error)
{
    probe.hls = true;
    Response response;
    if (!fetch(url, response, error))
        return false;
    std::string text(response.body.begin(), response.body.end());
    std::string parseError;
    std::string codecs;
    std::vector<Hls::Rendition> renditions;
    probe.mediaUrl = url;
    if (Hls::isMaster(text)) {
        std::string base = answeredFrom(response, url);
        if (!Hls::parseMaster(text, base, probe.variants, parseError, &renditions)) {
            error = { response.status, url, text.substr(0, kBodyKept), parseError };
            return false;
        }
        probe.master = text;
        probe.masterFrom = response.url;
        // The first variant the console's decoder takes, else the first with video.
        auto listed = codecsByUri(text, base);
        auto codecsOf = [&](const Hls::Variant& variant) {
            auto found = listed.find(variant.uri);
            return found == listed.end() ? std::string() : found->second;
        };
        auto& variants = probe.variants;
        auto chosen = std::find_if(variants.begin(), variants.end(), [&](const Hls::Variant& variant) {
            return codecsOf(variant).find("avc1") != std::string::npos;
        });
        if (chosen == variants.end())
            chosen = std::find_if(variants.begin(), variants.end(), [](const Hls::Variant& variant) { return !variant.audioOnly; });
        if (chosen == variants.end())
            chosen = variants.begin();
        probe.variant = static_cast<int>(chosen - variants.begin());
        probe.mediaUrl = chosen->uri;
        codecs = codecsOf(*chosen);
        if (!fetch(probe.mediaUrl, response, error))
            return false;
        text.assign(response.body.begin(), response.body.end());
    }
    if (!Hls::parseMedia(text, answeredFrom(response, probe.mediaUrl), probe.playlist, parseError)) {
        error = { response.status, probe.mediaUrl, text.substr(0, kBodyKept), parseError };
        return false;
    }
    probe.media = std::move(text);
    probe.mediaFrom = response.url;
    // HlsStream's rule for live, and a codec the console decodes.
    probe.live = !probe.playlist.ended && !probe.playlist.event && codecs.find("avc1") != std::string::npos;
    if (m_separateAudio && probe.variant >= 0) {
        const auto& group = probe.variants[probe.variant].audioGroup;
        bool separate = !group.empty() && std::any_of(renditions.begin(), renditions.end(), [&](const Hls::Rendition& rendition) {
            return rendition.type == Hls::Rendition::Type::Audio && rendition.group == group && !rendition.uri.empty();
        });
        if (separate)
            probe.vodOnly = "audio from a rendition playlist";
    }
    if (m_aes128 && probe.vodOnly.empty()) {
        bool encrypted = std::any_of(probe.playlist.segments.begin(), probe.playlist.segments.end(),
            [](const Hls::Segment& segment) { return segment.key.method == "AES-128"; });
        if (encrypted)
            probe.vodOnly = "AES-128 segments";
    }
    return true;
}

// HlsStream::fetch's retries: a 4xx says the same the next time, nothing, a 429 or a 5xx may pass.
bool Router::fetch(const std::string& url, Response& response, Error& error)
{
    for (int attempt = 1;; ++attempt) {
        response = m_fetcher->get(url, m_stop);
        if (m_stop)
            return false;
        failCutShort(response);
        if (response.ok())
            return true;
        if (!mayPass(response.status) || attempt >= kTries)
            break;
        if (!sleep(0.5))
            return false;
    }
    size_t kept = std::min(response.body.size(), kBodyKept);
    error.status = response.status;
    error.url = url;
    error.body.assign(response.body.begin(), response.body.begin() + kept);
    error.message = response.error.empty() ? "HTTP " + std::to_string(response.status) : response.error;
    return false;
}

bool Router::sleep(double seconds)
{
    std::unique_lock<std::mutex> locker(m_lock);
    m_wake.wait_for(locker, std::chrono::duration<double>(seconds), [this] { return m_stop.load(); });
    return !m_stop;
}

void Router::stopProbe()
{
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_stop = true;
        m_probeDone = false;
        m_wake.notify_all();
    }
    m_thread.join();
}

void Router::takeProbe()
{
    Probe probe;
    bool ok;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        if (!m_probeDone)
            return;
        m_probeDone = false;
        ok = m_probeOk;
        probe = std::move(m_probe);
        m_error = std::move(m_probeError);
    }
    m_thread.join();
    if (!ok) {
        m_state = State::Error;
        log("router: " + pathOf(m_url) + " -> failed (" + (m_error.status ? "HTTP " + std::to_string(m_error.status) : m_error.message.substr(0, m_error.message.find('?'))) + ")");
        return;
    }
    bool live = probe.hls && probe.live;
    Route route = live && m_liveFactory && probe.vodOnly.empty() ? Route::Live : Route::Vod;
    log("router: " + pathOf(m_url) + " -> " + (route == Route::Live ? "live" : "vod") + " (" + reasonFor(probe)
        + (live && !m_liveFactory ? ", no live backend" : "") + (live && !probe.vodOnly.empty() ? ", " + probe.vodOnly : "")
        + ")");
    auto backend = (route == Route::Live ? m_liveFactory : m_vodFactory)();
    if (!backend) {
        m_state = State::Error;
        m_error = { 0, m_url, "", route == Route::Live ? "no live backend" : "no VOD backend" };
        return;
    }
    m_route = route;
    backend->setVolume(m_volume);
    backend->setMuted(m_muted);
    backend->setRate(m_rate);
    if (m_tap)
        backend->setAudioTap(m_tap);
    backend->setMetadataOnly(m_metadataOnly);
    if (m_textTrack >= 0)
        backend->showTextTrack(m_textTrack);
    backend->loadProbed(m_url, m_startTime, probe);
    // After the load, which starts the backend on automatic quality.
    if (m_quality >= 0)
        backend->setQuality(m_quality);
    if (!m_paused)
        backend->play();
    install(std::move(backend));
}

void Router::install(std::unique_ptr<Backend> backend)
{
    std::lock_guard<std::mutex> locker(m_frameLock);
    if (!m_foreground)
        backend->foregroundReleased();
    m_backend = std::move(backend);
    m_shown = false;
}

void Router::dropBackend()
{
    std::unique_ptr<Backend> backend;
    bool shown;
    bool foreground;
    unsigned calls;
    {
        std::lock_guard<std::mutex> locker(m_frameLock);
        backend = std::move(m_backend);
        shown = m_shown;
        m_shown = false;
        foreground = m_foreground;
        calls = m_frameCalls;
    }
    if (!backend)
        return;
    backend->unload();
    // A call that starts after the backend came off got nothing, so the screen is done with its
    // last picture. In the background the screen doesn't draw.
    if (shown && foreground) {
        std::unique_lock<std::mutex> locker(m_frameLock);
        m_frameCalled.wait_for(locker, kScreenWait, [&] { return m_frameCalls != calls; });
    }
    backend.reset();
}

} // namespace Media
