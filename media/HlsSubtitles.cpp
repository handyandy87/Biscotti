#include "HlsSubtitles.h"

#include "WebVtt.h"

#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>

namespace Media {

namespace {

// libcurl and OpenSSL under it want the room, as the stream's own thread has.
constexpr size_t kStackSize = 512 * 1024;
constexpr int kTries = 3;
// How long a VOD segment that failed with nothing or a 5xx waits before it can be asked for again.
constexpr auto kLater = std::chrono::seconds(3);
// How many times such a segment is put off before it's left out.
constexpr int kLaterRounds = 3;

} // namespace

HlsSubtitles::HlsSubtitles(std::unique_ptr<Fetcher> fetcher, int track, const std::string& playlistUrl, Locate locate,
    Deliver deliver, Log log)
    : m_fetcher(std::move(fetcher))
    , m_track(track)
    , m_url(playlistUrl)
    , m_locate(std::move(locate))
    , m_deliver(std::move(deliver))
    , m_log(std::move(log))
{
    if (!m_thread.start(kStackSize, [this] { run(); }, placed("STREAM"), "HLS subtitles"))
        this->log("subtitles: track %d's thread didn't start", m_track);
}

HlsSubtitles::~HlsSubtitles()
{
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_stop = true;
    }
    m_wake.notify_all();
    m_thread.join();
}

void HlsSubtitles::log(const char* format, ...)
{
    char line[256];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(line, sizeof(line), format, arguments);
    va_end(arguments);
    if (m_log)
        m_log(line);
    else
        printf("%s\n", line);
}

bool HlsSubtitles::wait(double seconds)
{
    std::unique_lock<std::mutex> locker(m_lock);
    m_wake.wait_for(locker, std::chrono::duration<double>(seconds), [this] { return m_stop.load(); });
    return !m_stop;
}

bool HlsSubtitles::loadPlaylist()
{
    for (int attempt = 0; attempt < kTries && !m_stop; ++attempt) {
        Response response = m_fetcher->getLimited(m_url, Hls::kPlaylistLimits, m_stop);
        if (m_stop)
            return false;
        failCutShort(response);
        Hls::MediaPlaylist playlist;
        std::string error;
        if (response.ok()
            && Hls::parseMedia(std::string(response.body.begin(), response.body.end()), answeredFrom(response, m_url), playlist, error)) {
            m_playlist = std::move(playlist);
            m_starts.clear();
            double start = 0;
            for (auto& segment : m_playlist.segments) {
                m_starts.push_back(start);
                start += segment.duration;
            }
            return true;
        }
        log("subtitles: track %d's playlist failed (%d%s%s)", m_track, response.status, error.empty() ? "" : ", ",
            error.c_str());
        if (!wait(2))
            return false;
    }
    return false;
}

int HlsSubtitles::nextSegment(const Where& where)
{
    auto& segments = m_playlist.segments;
    if (segments.empty())
        return -1;
    if (where.live) {
        if (!m_liveStarted) {
            m_liveStarted = true;
            m_liveNext = segments[segments.size() > 3 ? segments.size() - 3 : 0].sequence;
        }
        for (size_t index = 0; index < segments.size(); ++index) {
            if (segments[index].sequence >= m_liveNext)
                return static_cast<int>(index);
        }
        return -1;
    }
    // The nearest one not fetched yet that overlaps the window, from the position forward first.
    int best = -1;
    double bestDistance = 0;
    for (size_t index = 0; index < segments.size(); ++index) {
        double start = m_starts[index];
        double end = start + segments[index].duration;
        if (end < where.position - kBehind || start > where.position + kAhead)
            continue;
        if (m_fetched.count(segments[index].sequence))
            continue;
        auto later = m_later.find(segments[index].sequence);
        if (later != m_later.end() && std::chrono::steady_clock::now() < later->second)
            continue;
        double distance = start >= where.position ? start - where.position : (where.position - start) + kAhead;
        if (best < 0 || distance < bestDistance) {
            best = static_cast<int>(index);
            bestDistance = distance;
        }
    }
    return best;
}

bool HlsSubtitles::readSegment(const Hls::Segment& segment, const Where& where, bool lastRound)
{
    Response response;
    for (int attempt = 0; attempt < kTries && !m_stop; ++attempt) {
        if (segment.range.length)
            response = m_fetcher->getRangeLimited(segment.uri, segment.range.offset, segment.range.length, Hls::kSegmentLimits, m_stop);
        else
            response = m_fetcher->getLimited(segment.uri, Hls::kSegmentLimits, m_stop);
        failCutShort(response);
        if (response.ok() || m_stop)
            break;
        if (!wait(1))
            return true;
    }
    if (!response.ok()) {
        bool later = mayPass(response.status) && !where.live && !lastRound;
        log("subtitles: track %d's segment %llu failed (%d), %s", m_track, static_cast<unsigned long long>(segment.sequence),
            response.status, later ? "asked for again later" : "left out");
        return !later;
    }
    WebVtt::Segment parsed;
    if (!WebVtt::parse(std::string(response.body.begin(), response.body.end()), parsed)) {
        log("subtitles: track %d's segment %llu isn't WebVTT, left out", m_track, static_cast<unsigned long long>(segment.sequence));
        return true;
    }
    double shift = 0;
    if (parsed.hasMap)
        shift = WebVtt::mediaShift(parsed, where.position - where.mediaToPlayer) + where.mediaToPlayer;
    else if (where.live) {
        if (!m_noMapLogged) {
            m_noMapLogged = true;
            log("subtitles: track %d is live with no X-TIMESTAMP-MAP, so its cues can't be placed", m_track);
        }
        return true;
    }
    std::vector<TextCue> cues;
    for (auto& cue : parsed.cues) {
        TextCue out;
        out.track = m_track;
        out.start = cue.start + shift;
        out.end = cue.end + shift;
        out.block = WebVtt::block(cue, out.start, out.end);
        cues.push_back(std::move(out));
    }
    ++m_segments;
    m_cues += static_cast<unsigned>(cues.size());
    if (m_segments == 1)
        log("subtitles: track %d's first segment, %u cues, %s", m_track, static_cast<unsigned>(cues.size()),
            parsed.hasMap ? "timed by its X-TIMESTAMP-MAP" : "timed by the playlist");
    if (!cues.empty())
        m_deliver(std::move(cues));
    return true;
}

void HlsSubtitles::run()
{
    if (!loadPlaylist()) {
        if (!m_stop)
            log("subtitles: track %d gave up on its playlist", m_track);
        return;
    }
    log("subtitles: track %d, %u segments%s", m_track, static_cast<unsigned>(m_playlist.segments.size()), m_playlist.ended ? "" : ", reloading");
    auto lastLoad = std::chrono::steady_clock::now();
    while (!m_stop) {
        Where where = m_locate();
        if (!where.known) {
            if (!wait(0.25))
                return;
            continue;
        }
        if (!m_playlist.ended) {
            double since = std::chrono::duration<double>(std::chrono::steady_clock::now() - lastLoad).count();
            double every = m_playlist.targetDuration > 0 ? m_playlist.targetDuration : 6;
            if (since >= every) {
                lastLoad = std::chrono::steady_clock::now();
                Hls::MediaPlaylist before = m_playlist;
                if (!loadPlaylist()) {
                    if (m_stop)
                        return;
                    m_playlist = std::move(before);
                }
            }
        }
        int index = nextSegment(where);
        if (index < 0) {
            if (!wait(0.5))
                return;
            continue;
        }
        Hls::Segment segment = m_playlist.segments[static_cast<size_t>(index)];
        m_fetched.insert(segment.sequence);
        m_liveNext = std::max(m_liveNext, segment.sequence + 1);
        if (!segment.key.method.empty()) {
            log("subtitles: track %d's segment %llu is encrypted, left out", m_track, static_cast<unsigned long long>(segment.sequence));
            continue;
        }
        auto put = m_laterRounds.find(segment.sequence);
        int rounds = put == m_laterRounds.end() ? 0 : put->second;
        if (!readSegment(segment, where, rounds + 1 >= kLaterRounds) && !where.live) {
            m_laterRounds[segment.sequence] = rounds + 1;
            m_fetched.erase(segment.sequence);
            m_later[segment.sequence] = std::chrono::steady_clock::now() + kLater;
        }
    }
}

} // namespace Media
