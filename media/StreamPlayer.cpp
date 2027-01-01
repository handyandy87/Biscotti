// The player in StreamPlayer.h.

#include "StreamPlayer.h"

#include "AudioDecoder.h"
#include "AudioFeed.h"
#include "DecoderWatch.h"
#include "PcmConvert.h"
#include "PixelRate.h"
#include "PlayerTuning.h"
#include "AudioOutput.h"
#include "audio/Output.h"
#include "AudioTap.h"
#include "CurlFetcher.h"
#include "EdgeWait.h"
#include "FeedWatch.h"
#include "Fmp4Demuxer.h"
#include "H264.h"
#include "ReadAhead.h"
#include "Retry.h"
#include "TsDemuxer.h"

#include <coreinit/debug.h>
#include <coreinit/time.h>
#ifdef __WIIU__
#include <malloc.h>
#if __has_include(<wiiucompat.h>)
#include <wiiucompat.h>
// Only there when the app links with libwiiucompat's malloc timing.
extern "C" void wiiu_malloc_window(struct wiiu_malloc_window*) __attribute__((weak));
#define PLAYER_MALLOC_WINDOW 1
#endif
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace Media {

namespace {

using namespace PlayerTuning;

// Short of the media a stall at the live edge waits for, since a segment's audio can end a frame or
// two short of its length.
constexpr double kCushionSlack = 0.1;
// The bits a second the last player's segments came at, for where the next one starts live. A
// float, which Espresso loads and stores in one instruction.
std::atomic<float> lastRate { 0 };
// The one on screen, the ones decoded ahead of it and the ones the decoder holds back to reorder,
// and the largest access unit, both what HardwareH264 sets aside.
constexpr int kTextures = HardwareH264::kTextures;
constexpr size_t kMaxUnit = HardwareH264::kMaxUnit;
// How long a load waits for another player to give the decoder back.
constexpr auto kLeaseWait = std::chrono::seconds(2);
// Units written to the dump, when there is one: 15 s at 60 fps.
constexpr unsigned kDumpUnits = 900;
// Where a segment that jumps by kJump follows on from past an edge: half a frame, or kJump when
// the frame's length isn't known.
constexpr double kHalfFrame = 0.008;
// How long a mark playing got to stays for the screen's first picture past it.
constexpr double kMarkKept = 2;
// With trace on, a wait this long between the screen's calls for a picture counts: three frames
// at 60 Hz.
constexpr double kScreenGap = 0.05;
// Trace lines waiting to be written, past which the oldest go.
constexpr size_t kTraceLines = 1000;

double now()
{
    return static_cast<double>(OSTicksToMicroseconds(OSGetSystemTime())) / 1e6;
}

// An SPS for the log: profile, level, size, reference frames, order count type and reorder count.
std::string describeSps(const std::vector<uint8_t>& sps)
{
    H264::SequenceInfo info;
    if (sps.empty() || !H264::sequenceInfo(sps.data(), sps.size(), info))
        return "no SPS";
    const char* profile = info.profile == 66 ? "Baseline" : info.profile == 77 ? "Main" : info.profile == 100 ? "High" : "profile";
    char text[160];
    int length = snprintf(text, sizeof(text), "%s %u.%u", profile, info.level / 10, info.level % 10);
    if (info.parsed && length < static_cast<int>(sizeof(text)))
        snprintf(text + length, sizeof(text) - length, " %ux%u, %u refs, order count type %u, reorder %d", info.width,
            info.height, info.refs, info.orderType, info.reorder);
    return text;
}

// A decoded frame's planar float as interleaved 16-bit, which AudioOutput takes.
void interleave(const AudioFrame& frame, std::vector<int16_t>& pcm)
{
    appendInterleavedPcm16(pcm, frame.samples, frame.channels, [&](size_t channel) { return frame.channel(channel); });
}

} // namespace

StreamPlayer::StreamPlayer(Options options)
    : m_options(std::move(options))
    , m_textureSession(kTextures, 0)
{
    // A test run can set these through the environment, the way WEBKIT_CURL_VERBOSE works.
    if (const char* value = getenv("PLAYER_TRACE"))
        m_options.trace = m_options.trace || atoi(value) > 0;
    if (const char* value = getenv("PLAYER_CATCH_UP"))
        m_catchUp = atoi(value) > 0;
    if (const char* value = getenv("PLAYER_THREAD_WATCH"))
        m_options.threadWatch = m_options.threadWatch || atoi(value) > 0;
    if (const char* value = getenv("PLAYER_CPU_METER"))
        m_options.cpuMeter = m_options.cpuMeter || atoi(value) > 0;
    if (const char* value = getenv("PLAYER_RATE_LIMIT"))
        m_options.rateLimit = atof(value);
    if (const char* value = getenv("PLAYER_RECEIVE_BUFFER"))
        m_options.receiveBuffer = atoi(value);
    if (const char* value = getenv("PLAYER_SPS_RESTART"))
        m_options.spsRestart = atoi(value) > 0;
    if (const char* value = getenv("PLAYER_EDGE_CUSHION"))
        m_options.edgeCushion = atoi(value) > 0;
    if (const char* value = getenv("PLAYER_LIVE_RECONNECT"))
        m_options.liveReconnect = atof(value);
    if (const char* value = getenv("PLAYER_LIVE_START"))
        m_options.liveStart = atoi(value);
    m_aheadCap = readAheadBytes(getenv("PLAYER_READAHEAD_MB"));
    if (const char* value = getenv("PLAYER_CAPTIONS"))
        m_captionsOn = atoi(value) > 0;
    if (const char* value = getenv("PLAYER_TEXTURE_WAIT"))
        m_options.textureWait = std::max(0.0, atof(value));
    Placement stream = placed("STREAM");
    if (m_options.streamPriority < 0)
        m_options.streamPriority = stream.priority;
    Placement audio = placed("AUDIO");
    if (m_options.audioCore < 0)
        m_options.audioCore = audio.core;
#ifdef __WIIU__
    wiiu_threads_report();
#endif

    CurlFetcher::Options fetcherOptions;
    fetcherOptions.caFile = m_options.caFile;
    fetcherOptions.userAgent = m_options.userAgent;
    fetcherOptions.rateLimit = m_options.rateLimit;
    // A live segment lasts 2 s, so one that stops coming for longer than a few of those is better
    // off tried again on a new connection.
    fetcherOptions.connectSeconds = 8;
    fetcherOptions.stallSeconds = 5;
    fetcherOptions.receiveBuffer = m_options.receiveBuffer;
    fetcherOptions.sampleQueue = m_options.trace;
    if (!m_options.fetcher)
        m_fetcher = std::make_unique<CurlFetcher>(std::move(fetcherOptions));
    Fetcher& fetcher = m_options.fetcher ? *m_options.fetcher : *m_fetcher;
    HlsStream::Client& client = *this;
    m_stream = std::make_unique<HlsStream>(fetcher, client, kMaxAhead, m_options.maxHeight, stream.core, m_options.streamPriority);
    m_stream->setReconnect(m_options.liveReconnect);
    m_stream->setMaxAheadBytes(m_aheadCap);
    double pixelRate = m_options.maxPixelRate;
    m_stream->setPlayable([pixelRate](const Hls::Variant& variant) { return withinPixelRate(variant, pixelRate); });
    m_stream->setDecodable([](const Hls::Variant& variant) {
        return variant.width && variant.height ? HardwareH264::fitOver(variant.width, variant.height) : std::string();
    });
    // The owner sets the decoder's block aside when it's first asked, so now, while the heap is
    // still in one piece. A setup that finds nothing set aside tries again for just what its stream
    // needs.
    if (!HardwareH264::shared().reserved())
        log("no memory set aside for the video decoder");
    // Before the threads start, which read it. The page's calls come on this thread.
    if (m_options.trace) {
        m_traceStart = now();
        // Below everything the player and the page run, so writing the log never holds them up.
        m_traceThread.start(64 * 1024, [this] { traceLoop(); }, placed("TRACE"), "Player trace");
        m_watch = std::make_unique<ThreadWatch>();
        m_watch->watch("stream", m_stream->thread().native());
        m_watch->watch("engine", ThreadWatch::current());
        m_watch->watch("decode", m_decodeThread.native());
        m_watch->watch("audio", m_audioThread.native());
        m_watch->start(m_options.threadWatch, m_options.cpuMeter);
#ifdef PLAYER_MALLOC_WINDOW
        // The trace's report reads the timing every 10 s, so its first window starts here.
        if (wiiu_malloc_window) {
            struct wiiu_malloc_window window { };
            wiiu_malloc_window(&window);
        }
#endif
        std::string receiveBuffer = m_options.receiveBuffer < 0 ? "the default" : std::to_string(m_options.receiveBuffer);
        trace("tracing, %s, %s, receive buffer %s, stream priority %d, audio core %d, %s, %s",
            m_options.threadWatch ? "sampling threads" : "no sampling", m_options.cpuMeter ? "cpu meter on" : "no cpu meter",
            receiveBuffer.c_str(), m_options.streamPriority,
            m_options.audioCore, m_options.spsRestart ? "a new SPS sets the decoder up again" : "a new SPS goes to the running decoder",
            m_options.edgeCushion ? "a stall at the live edge waits for three segments" : "every stall waits for 1 s");
    }
    m_decodeThread.start(256 * 1024, [this] { decodeLoop(); }, placed("DECODE"), "Video decode");
    m_audioThread.start(256 * 1024, [this] { audioLoop(); }, m_options.audioCore, audio.priority, "Audio feed");
}

StreamPlayer::~StreamPlayer()
{
    m_stream->stop();
    if (uint32_t rate = m_stream->throughput())
        lastRate = static_cast<float>(rate);
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_quit = true;
        m_changed.notify_all();
    }
    m_decodeThread.join();
    m_audioThread.join();
    {
        std::lock_guard<std::mutex> locker(m_traceLock);
        m_traceQuit = true;
        m_traceChanged.notify_all();
    }
    m_traceThread.join();
}

// A trace line with the time it was made, for the trace thread to write. It only takes
// m_traceLock, so any thread can call it, m_lock held or not.
void StreamPlayer::trace(const char* format, ...)
{
    char line[320];
    int length = snprintf(line, sizeof(line), "[%.3f] ", now() - m_traceStart);
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(line + length, sizeof(line) - length, format, arguments);
    va_end(arguments);
    std::lock_guard<std::mutex> locker(m_traceLock);
    if (m_traceQueue.size() >= kTraceLines) {
        m_traceQueue.pop_front();
        ++m_traceDropped;
    }
    m_traceQueue.push_back(line);
    m_traceChanged.notify_all();
}

// On the trace thread: every line queued goes to the log, until the player goes.
void StreamPlayer::traceLoop()
{
    std::unique_lock<std::mutex> locker(m_traceLock);
    while (!m_traceQuit || !m_traceQueue.empty()) {
        if (m_traceQueue.empty()) {
            m_traceChanged.wait(locker);
            continue;
        }
        std::deque<std::string> lines;
        lines.swap(m_traceQueue);
        unsigned dropped = m_traceDropped;
        m_traceDropped = 0;
        locker.unlock();
        if (dropped)
            log("%u trace lines went for want of room", dropped);
        for (auto& line : lines)
            log("%s", line.c_str());
        locker.lock();
    }
}

void StreamPlayer::log(const char* format, ...)
{
    char line[256];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(line, sizeof(line), format, arguments);
    va_end(arguments);
    if (m_options.log)
        m_options.log(line);
    else
        OSReport("player: %s\n", line);
}

void StreamPlayer::stopStream()
{
    m_stream->stop();
    // With the stream's thread stopped, its demuxing state can go too.
    m_demuxer.reset();
    m_transportStream = false;
    m_packedAudio = false;
    m_init.clear();
    m_initFresh = false;
    m_timelineStarted = false;
    m_shift = 0;
    m_lastConfig.clear();
    m_lastSet = false;
    m_segmentVideo.clear();
    m_segmentAudio.clear();
    m_segmentAd = false;
    m_lastAd = false;
}

void StreamPlayer::newSessionLocked(double startTime)
{
    ++m_session;
    m_startTime = startTime;
    m_offset = 0;
    m_offsetKnown = false;
    m_ended = false;
    m_videoUnits.clear();
    m_audioUnits.clear();
    m_hasVideo = false;
    m_hasAudio = false;
    m_firstTime = -1;
    m_demuxedEnd = -1;
    m_videoEnd = -1;
    m_audioEnd = -1;
    m_marks.clear();
    m_adPlaying = false;
    m_adCue = { };
    m_adTime = 0;
    m_adHoles = 0;
    m_captions.reset(startTime);
    m_clockValid = false;
    m_clockRunning = false;
    m_resumeAhead = 0;
    for (auto& picture : m_ready)
        m_freeTextures.push_back(picture.texture);
    m_ready.clear();
    m_changed.notify_all();
}

void StreamPlayer::load(const std::string& url, double startTime)
{
    stopStream();
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_url = url;
        ++m_load;
        m_state = State::Loading;
        m_paused = true;
        m_variants.clear();
        m_quality = -1;
        m_autoQuality = true;
        m_error = { };
        m_reconnecting = false;
        resetLoadLocked();
        newSessionLocked(std::max(startTime, 0.0));
    }
    m_stream->setLiveStart(m_options.liveStart, lastRate.load());
    m_stream->start(url, std::max(startTime, 0.0), -1);
}

void StreamPlayer::unload()
{
    stopStream();
    std::lock_guard<std::mutex> locker(m_lock);
    m_url.clear();
    ++m_load;
    m_state = State::Idle;
    m_paused = true;
    m_variants.clear();
    m_quality = -1;
    m_autoQuality = true;
    m_error = { };
    m_reconnecting = false;
    resetLoadLocked();
    newSessionLocked(0);
}

void StreamPlayer::resetLoadLocked()
{
    m_sawVideo = false;
    m_sawAudio = false;
    m_presenting = false;
    m_seeks = 0;
    m_framesShown = m_framesDropped = 0;
    m_captions = Cea608::Track();
    m_captionsLogged = false;
}

void StreamPlayer::play()
{
    std::lock_guard<std::mutex> locker(m_lock);
    if (m_state == State::Idle || m_state == State::Error)
        return;
    m_paused = false;
    if (m_state == State::Ready || m_state == State::Paused)
        m_state = State::Playing;
    m_changed.notify_all();
}

void StreamPlayer::pause()
{
    std::lock_guard<std::mutex> locker(m_lock);
    m_paused = true;
    if (m_state == State::Playing)
        m_state = State::Paused;
    m_changed.notify_all();
}

// Live can't seek, so a seek lands where it is. Seeking is FfmpegBackend's, which the Router gives
// everything else.
void StreamPlayer::seek(double seconds)
{
    {
        std::lock_guard<std::mutex> locker(m_lock);
        ++m_seeks;
    }
    log("seek to %.1f s left alone, live can't seek", seconds);
}

bool StreamPlayer::setQuality(int index)
{
    std::string url;
    double position = 0;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        if (m_url.empty() || m_state == State::Error || index >= static_cast<int>(m_variants.size()))
            return false;
        m_autoQuality = index < 0;
        if (index >= 0)
            m_quality = index;
        // Handing the choice back, or picking what's playing, waits for the stream's next
        // segment. A different pick starts over from here, rather than play out what's queued.
        if (index >= 0 && index != m_stream->variant() && m_offsetKnown) {
            url = m_url;
            position = currentTimeLocked();
        }
    }
    if (url.empty())
        m_stream->setVariant(index);
    else
        restart(url, position, index);
    return true;
}

// Starts the stream over near its live end, with what's queued thrown away and its time going on
// from seconds.
void StreamPlayer::restart(const std::string& url, double seconds, int variant)
{
    stopStream();
    {
        std::lock_guard<std::mutex> locker(m_lock);
        if (m_state == State::Ready)
            m_state = State::Loading;
        else if (m_state != State::Loading)
            m_state = State::Buffering;
        newSessionLocked(seconds);
    }
    m_stream->start(url, seconds, variant);
}

void StreamPlayer::setVolume(double volume)
{
    std::lock_guard<std::mutex> locker(m_lock);
    m_volume = std::clamp(volume, 0.0, 1.0);
    m_changed.notify_all();
}

void StreamPlayer::setMuted(bool muted)
{
    std::lock_guard<std::mutex> locker(m_lock);
    m_muted = muted;
    m_changed.notify_all();
}

void StreamPlayer::setAudioTap(std::shared_ptr<AudioTap> tap)
{
    std::lock_guard<std::mutex> locker(m_lock);
    m_tap = std::move(tap);
    m_changed.notify_all();
}

Media::Status StreamPlayer::mediaStatus()
{
    Media::Status status;
    static_cast<Biscotti::Player::Status&>(status) = this->status();
    std::lock_guard<std::mutex> locker(m_lock);
    status.live = true;
    status.hasVideo = m_sawVideo;
    status.hasAudio = m_sawAudio;
    status.presenting = m_presenting;
    status.seekGeneration = m_seeks;
    status.framesShown = m_framesShown;
    status.framesDropped = m_framesDropped;
    return status;
}

std::vector<TextTrack> StreamPlayer::textTracks()
{
    std::lock_guard<std::mutex> locker(m_lock);
    if (!m_captionsOn || !m_captions.seen())
        return { };
    TextTrack track;
    track.format = TextTrack::Format::Text;
    track.captions = true;
    track.label = "CC1";
    return { track };
}

std::vector<TextCue> StreamPlayer::takeTextCues()
{
    std::lock_guard<std::mutex> locker(m_lock);
    return m_captions.takeCues();
}

Biscotti::Player::Status StreamPlayer::status()
{
    std::lock_guard<std::mutex> locker(m_lock);
    Status status;
    status.state = m_state;
    status.paused = m_paused;
    status.currentTime = currentTimeLocked();
    status.duration = std::numeric_limits<double>::infinity();
    if (m_offsetKnown && m_demuxedEnd + m_offset > status.currentTime)
        status.buffered.push_back({ status.currentTime, m_demuxedEnd + m_offset });
    for (auto& variant : m_variants) {
        Quality quality;
        quality.name = variant.name;
        quality.bandwidth = variant.bandwidth;
        quality.width = variant.width;
        quality.height = variant.height;
        quality.frameRate = variant.frameRate;
        status.qualities.push_back(std::move(quality));
    }
    status.quality = m_quality;
    status.autoQuality = m_autoQuality;
    status.videoWidth = m_pictureWidth;
    status.videoHeight = m_pictureHeight;
    status.volume = m_volume;
    status.muted = m_muted;
    status.error = m_error;
    status.reconnecting = m_reconnecting && m_state != State::Error;
    if (m_captionsOn)
        status.caption.text = m_captions.at(status.currentTime, status.caption.changes, &status.caption.startTime);
    if (m_adPlaying) {
        status.ad.active = true;
        status.ad.rollType = m_adCue.rollType;
        status.ad.podPosition = m_adCue.podPosition;
        status.ad.podLength = m_adCue.podLength;
        status.ad.duration = m_adCue.duration;
        status.ad.startTime = m_offsetKnown ? std::max(m_adTime + m_offset, 0.0) : m_startTime;
    }
    return status;
}

void StreamPlayer::variants(const std::vector<Hls::Variant>& variants)
{
    std::lock_guard<std::mutex> locker(m_lock);
    m_variants = variants;
    if (m_autoQuality && !variants.empty())
        m_quality = m_stream->variant();
}

void StreamPlayer::filtered(const std::string& summary)
{
    log("%s", summary.c_str());
}

void StreamPlayer::listed(const std::string& line)
{
    log("%s", line.c_str());
}

void StreamPlayer::chose(const Hls::Variant& variant, const std::string& why)
{
    log("starting on %s, %ux%u, %.1f Mbit/s: %s", variant.name.c_str(), variant.width, variant.height,
        variant.bandwidth / 1e6, why.c_str());
}

void StreamPlayer::reconnecting(bool on, double seconds)
{
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_reconnecting = on;
        m_reconnectStart = on ? now() : 0;
    }
    if (on)
        log("live: reconnecting, neither the playlist nor the master answers, trying for up to %.0f s", m_options.liveReconnect);
    else
        log("live: reconnected after %.1f s", seconds);
}

void StreamPlayer::liveStarted(int segments, const std::string& why)
{
    if (segments < 0)
        log("live: starts where EXT-X-START says");
    else
        log("live: starts %d segments back, %s", segments, why.c_str());
}

// Behind the Router only live comes here. A playlist that has ended, with PLAYER_ROUTER=0, plays
// through the same way, with no duration and no seeking.
void StreamPlayer::playlist(bool, double)
{
}

bool StreamPlayer::chunk(const HlsStream::Chunk& chunk)
{
    auto onSample = [this](Sample&& sample) { takeSample(std::move(sample)); };
    // An edge: the times can start over, or a stitched ad starts or ends.
    bool edge = !chunk.init && (chunk.discontinuity || chunk.adStart || chunk.ad != m_lastAd);
    if (chunk.init) {
        m_demuxer = std::make_unique<Fmp4Demuxer>(onSample);
        m_transportStream = false;
        m_packedAudio = false;
        m_init.assign(chunk.data, chunk.data + chunk.size);
        m_initFresh = true;
    } else if (TsDemuxer::sniff(chunk.data, chunk.size) && (!m_transportStream || edge)) {
        // A transport stream's clock can start over at an edge, and a new demuxer won't take that
        // for a wrap.
        m_demuxer = std::make_unique<TsDemuxer>(onSample);
        m_transportStream = true;
        m_packedAudio = false;
    } else if (!m_transportStream && m_init.empty() && TsDemuxer::sniffPacked(chunk.data, chunk.size) && (!m_packedAudio || edge)) {
        // Packed audio: AAC, MP3 or AC-3 frames behind an ID3 tag with their time on TS's clock.
        m_demuxer = std::make_unique<TsDemuxer>(onSample, TsDemuxer::Input::PackedAudio);
        m_packedAudio = true;
    } else if (edge && !m_transportStream && !m_initFresh && !m_init.empty()) {
        // An fMP4 edge with no init of its own starts over from the last one, so nothing half read
        // before it carries over.
        m_demuxer = std::make_unique<Fmp4Demuxer>(onSample);
        m_demuxer->append(m_init.data(), m_init.size());
    }
    if (!m_demuxer) {
        std::lock_guard<std::mutex> locker(m_lock);
        failLocked(0, m_url, "", "media came before any init segment");
        return false;
    }
    if (!chunk.init)
        m_initFresh = false;
    m_segmentAd = chunk.ad;
    m_segmentVideo.clear();
    m_segmentAudio.clear();
    double demuxStart = now();
    bool read = m_demuxer->append(chunk.data, chunk.size);
    if (read && !chunk.init) {
        m_demuxer->flush();
        queueSegment(chunk, edge);
    }
    for (auto& note : m_demuxer->takeNotes()) {
        if (m_notes.insert(note).second)
            log("demux: %s", note.c_str());
    }

    std::unique_lock<std::mutex> locker(m_lock);
    if (!read) {
        failLocked(0, m_url, "", "the stream didn't read: " + m_demuxer->error());
        return false;
    }
    for (auto& track : m_demuxer->tracks()) {
        m_hasVideo = m_hasVideo || track.kind == TrackKind::Video;
        m_hasAudio = m_hasAudio || track.kind == TrackKind::Audio;
    }
    m_sawVideo = m_sawVideo || m_hasVideo;
    m_sawAudio = m_sawAudio || m_hasAudio;
    if (!chunk.init && m_autoQuality)
        m_quality = chunk.variant;
    m_changed.notify_all();
    bool going = !m_quit && m_state != State::Error;
    if (!m_options.trace || chunk.init)
        return going;
    m_lastChunkAt = now();
    double ahead = m_demuxedEnd - clockLocked();
    locker.unlock();
    trace("%s, demuxed in %.0f ms, %.1f s ahead", m_fetchLine.c_str(), (now() - demuxStart) * 1000, ahead);
    return going;
}

// On the stream's thread.
void StreamPlayer::retrying(HlsStream::Fetch what, int failed, double wait, double ahead, bool linkBack)
{
    log("retry: %s", retryNote(HlsStream::name(what), failed, wait, ahead, linkBack).c_str());
}

// On the stream's thread. A segment's line waits for chunk() to say how it demuxed.
void StreamPlayer::fetched(HlsStream::Fetch what, uint64_t sequence, const Response& response)
{
    if (!m_options.trace)
        return;
    char line[320];
    int length;
    if (what == HlsStream::Fetch::Playlist)
        length = snprintf(line, sizeof(line), "playlist");
    else
        length = snprintf(line, sizeof(line), "%s %llu", what == HlsStream::Fetch::Init ? "init" : "segment",
            static_cast<unsigned long long>(sequence));
    if (!response.ok()) {
        snprintf(line + length, sizeof(line) - length, " failed after %.2f s: %s", response.total,
            response.error.empty() ? ("HTTP " + std::to_string(response.status)).c_str() : response.error.c_str());
        trace("%s", line);
        return;
    }
    double megabits = response.total > 0 ? response.body.size() * 8 / response.total / 1e6 : 0;
    length += snprintf(line + length, sizeof(line) - length, ": %zu KB in %.2f s, first byte at %.2f s, %.1f Mbit/s, ",
        response.body.size() / 1024, response.total, response.firstByte, megabits);
    if (response.newConnection) {
        length += snprintf(line + length, sizeof(line) - length,
            "new connection, connected at %.2f s, TLS done at %.2f s, receive buffer %d", response.connect,
            response.tls, response.receiveBuffer);
        // A line of its own, since a segment's line gets longer still in chunk().
        if (!response.socketOptions.empty())
            trace("socket options: %s", response.socketOptions.c_str());
    } else
        length += snprintf(line + length, sizeof(line) - length, "connection reused");
    if (response.queuedMost >= 0 && length < static_cast<int>(sizeof(line)))
        snprintf(line + length, sizeof(line) - length, ", queued at most %d KB, %d KB on average",
            response.queuedMost / 1024, response.queuedAverage / 1024);
    if (what == HlsStream::Fetch::Segment)
        m_fetchLine = line;
    else
        trace("%s", line);
}

// On the stream's thread.
void StreamPlayer::picked(const Hls::Variant& variant, double throughput)
{
    log("switching to %s, %.1f Mbit/s, for segments coming at %.1f Mbit/s", variant.name.c_str(),
        variant.bandwidth / 1e6, throughput / 1e6);
}

void StreamPlayer::gap(uint64_t sequence, double duration, bool alternate)
{
    log("hls gap: skipped %s segment %llu, %.3f s", alternate ? "audio" : "main", static_cast<unsigned long long>(sequence),
        duration);
}

// On the stream's thread, from the demuxer: into the segment's own lists, in its own times.
void StreamPlayer::takeSample(Sample&& sample)
{
    const Track* track = m_demuxer->track(sample.trackId);
    if (!track || !track->timescale || track->kind == TrackKind::Other)
        return;
    bool video = track->kind == TrackKind::Video;
    double time = static_cast<double>(video ? sample.presentationTime : sample.decodeTime) / track->timescale;
    double duration = static_cast<double>(sample.duration) / track->timescale;
    if (video) {
        VideoUnit unit;
        unit.time = time;
        unit.duration = duration;
        unit.keyframe = sample.keyframe;
        unit.ad = m_segmentAd;
        if (sample.keyframe) {
            H264::pictureSizeIn(sample.data.data(), sample.data.size(), unit.width, unit.height);
            unit.sps = H264::spsIn(sample.data.data(), sample.data.size());
        } else
            unit.reference = H264::pictureKind(sample.data.data(), sample.data.size()).reference;
        unit.data = std::move(sample.data);
        m_segmentVideo.push_back(std::move(unit));
        return;
    }
    AudioUnit unit;
    unit.time = time;
    unit.duration = duration;
    unit.ad = m_segmentAd;
    unit.data = std::move(sample.data);
    if (!m_lastSet || track->audioCodec != m_lastCodec || track->audioConfig != m_lastConfig) {
        m_lastSet = true;
        m_lastCodec = track->audioCodec;
        m_lastConfig = track->audioConfig;
        unit.opensDecoder = true;
        unit.codec = m_lastCodec;
        unit.config = m_lastConfig;
    }
    m_audioRate = track->sampleRate;
    m_audioChannels = track->channels;
    m_segmentAudio.push_back(std::move(unit));
}

// On the stream's thread, with a segment all demuxed: moves it to follow on from what's queued,
// marks where an ad or live starts, and queues it. Both tracks move by the same amount, so what's
// between them stays as it came: an ad's audio starting 146 ms after its first picture comes out
// as that much silence.
void StreamPlayer::queueSegment(const HlsStream::Chunk& chunk, bool edge)
{
    constexpr double none = std::numeric_limits<double>::infinity();
    double videoStart = none;
    double audioStart = none;
    for (auto& unit : m_segmentVideo)
        videoStart = std::min(videoStart, unit.time);
    for (auto& unit : m_segmentAudio)
        audioStart = std::min(audioStart, unit.time);
    double earliest = std::min(videoStart, audioStart);
    if (earliest == none)
        return;

    std::unique_lock<std::mutex> locker(m_lock);
    bool moved = false;
    double shiftBefore = m_shift;
    if (!m_timelineStarted) {
        m_timelineStarted = true;
        // The segments are timed from where this session joined the stream.
        m_offset = m_startTime - earliest;
        m_offsetKnown = true;
    } else if (edge) {
        // Judged on the video where both have it, since the audio can have holes.
        double off;
        double frame;
        if (videoStart != none && m_videoEnd >= 0) {
            off = videoStart + m_shift - m_videoEnd;
            frame = m_segmentVideo.front().duration;
        } else if (audioStart != none && m_audioEnd >= 0) {
            off = audioStart + m_shift - m_audioEnd;
            frame = m_segmentAudio.front().duration;
        } else {
            off = earliest + m_shift - m_demuxedEnd;
            frame = 0;
        }
        moved = std::fabs(off) > (frame > 0 ? frame / 2 : kHalfFrame);
    } else
        moved = std::fabs(earliest + m_shift - m_demuxedEnd) > kJump;
    if (moved)
        m_shift = m_demuxedEnd - earliest;

    double start = earliest + m_shift;
    bool marked = false;
    if (chunk.ad && (chunk.adStart || !m_lastAd)) {
        m_marks.push_back({ start, true, chunk.cue });
        marked = true;
    } else if (!chunk.ad && m_lastAd) {
        m_marks.push_back({ start, false, { } });
        marked = true;
    }
    bool wasAd = m_lastAd;
    m_lastAd = chunk.ad;
    if (m_firstTime < 0)
        m_firstTime = start;
    if (!m_segmentVideo.empty())
        m_segmentVideo.front().edge = edge;
    std::vector<uint8_t> sps;
    std::vector<double> times;
    for (auto& unit : m_segmentVideo) {
        unit.time += m_shift;
        if (m_captionsOn)
            m_captions.accessUnit(unit.data.data(), unit.data.size(), unit.time + m_offset);
        m_demuxedEnd = std::max(m_demuxedEnd, unit.time + unit.duration);
        m_videoEnd = std::max(m_videoEnd, unit.time + unit.duration);
        if (sps.empty() && !unit.sps.empty())
            sps = unit.sps;
        if (m_options.trace)
            times.push_back(unit.time);
        m_videoUnits.push_back(std::move(unit));
    }
    for (auto& unit : m_segmentAudio) {
        unit.time += m_shift;
        m_demuxedEnd = std::max(m_demuxedEnd, unit.time + unit.duration);
        m_audioEnd = std::max(m_audioEnd, unit.time + unit.duration);
        m_audioUnits.push_back(std::move(unit));
    }
    m_segmentVideo.clear();
    m_segmentAudio.clear();
    double offset = m_offset;
    bool firstCaptions = m_captions.seen() && !m_captionsLogged;
    m_captionsLogged = m_captionsLogged || firstCaptions;
    locker.unlock();

    if (firstCaptions)
        log("captions: 608 CC1 in the video, first in the segment at %.1f s", start + offset);

    if (!m_options.trace || (!moved && !marked))
        return;
    const char* what = chunk.ad || wasAd ? "ad" : "edge";
    if (moved)
        trace("%s: segment %llu (%s) moved %+.3f s to follow on at %.3f s, %.3f s in the playlist", what,
            static_cast<unsigned long long>(chunk.sequence), chunk.ad ? "ad" : "live", m_shift - shiftBefore, start,
            start + offset);
    if (!marked)
        return;
    // The frame rate from the first two steps between pictures, since an ad's VUI timing says
    // nothing true.
    std::sort(times.begin(), times.end());
    double fps = times.size() >= 3 && times[2] > times[0] ? 2 / (times[2] - times[0]) : 0;
    std::string summary = describeSps(sps);
    if (chunk.ad)
        trace("ad: %s %d of %d, creative %s, %.3f s, fetched and marked at %.3f s: %s, %.2f fps, audio %u Hz %u ch",
            chunk.cue.rollType.empty() ? "ad" : chunk.cue.rollType.c_str(), chunk.cue.podPosition + 1, chunk.cue.podLength,
            chunk.cue.creative.empty() ? "unknown" : chunk.cue.creative.c_str(), chunk.cue.duration, start, summary.c_str(),
            fps, m_audioRate, m_audioChannels);
    else
        trace("ad: live fetched and marked at %.3f s: %s, %.2f fps, audio %u Hz %u ch", start, summary.c_str(), fps,
            m_audioRate, m_audioChannels);
}

// On the audio thread: the marks the clock has got to, and letting go of those done with.
void StreamPlayer::markLocked(double clock)
{
    for (auto& mark : m_marks) {
        if (mark.heard)
            continue;
        if (clock < mark.time - kPictureLead)
            break;
        mark.heard = true;
        if (mark.ad && !m_adPlaying)
            m_adHoles = 0;
        m_adPlaying = mark.ad;
        m_adCue = mark.cue;
        m_adTime = mark.time;
        if (!m_options.trace)
            continue;
        if (mark.ad)
            trace("ad: %s %d of %d playing at %.2f s, clock %.3f s, marked at %.3f s",
                mark.cue.rollType.empty() ? "ad" : mark.cue.rollType.c_str(), mark.cue.podPosition + 1, mark.cue.podLength,
                currentTimeLocked(), clock, mark.time);
        else
            trace("ad: live again at %.2f s, clock %.3f s, marked at %.3f s, %u holes filled with silence in the break",
                currentTimeLocked(), clock, mark.time, m_adHoles);
    }
    while (!m_marks.empty() && m_marks.front().heard
        && (m_marks.front().seen || !m_hasVideo || clock > m_marks.front().time + kMarkKept))
        m_marks.pop_front();
}

double StreamPlayer::ahead()
{
    std::lock_guard<std::mutex> locker(m_lock);
    if (m_demuxedEnd < 0)
        return 0;
    return m_demuxedEnd - clockLocked();
}

// On the stream's thread, which also fills the segment's units.
uint64_t StreamPlayer::aheadBytes()
{
    uint64_t held = heldBytes(m_segmentVideo) + heldBytes(m_segmentAudio);
    double ahead = 0;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        held += heldBytes(m_videoUnits) + heldBytes(m_audioUnits);
        ahead = m_demuxedEnd < 0 ? 0 : m_demuxedEnd - clockLocked();
    }
    double time = now();
    if (m_aheadCap && held >= m_aheadCap && ahead >= HlsStream::kBytesFloor
        && (m_aheadCapLogged < 0 || time - m_aheadCapLogged >= kReadAheadLogGap)) {
        m_aheadCapLogged = time;
        log("media: read-ahead held %.1f MB of %u, %.1f s ahead", static_cast<double>(held) / (1024 * 1024),
            static_cast<unsigned>(m_aheadCap / (1024 * 1024)), ahead);
    }
    return held;
}

void StreamPlayer::failed(int status, const std::string& url, const std::string& body, const std::string& message)
{
    double tried = 0;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        if (m_reconnecting)
            tried = now() - m_reconnectStart;
        failLocked(status, url, body, message);
    }
    if (tried > 0)
        log("live: gave up reconnecting after %.1f s", tried);
}

void StreamPlayer::ended()
{
    std::lock_guard<std::mutex> locker(m_lock);
    m_ended = true;
    m_changed.notify_all();
}

// The first failure is the one the page hears about.
void StreamPlayer::failLocked(int status, const std::string& url, const std::string& body, const std::string& message)
{
    if (m_state == State::Error || m_state == State::Idle)
        return;
    m_error = { status, url, body, message };
    m_state = State::Error;
    m_changed.notify_all();
}

// Where playing is, in the playlist's seconds.
double StreamPlayer::currentTimeLocked() const
{
    return m_clockValid && m_offsetKnown ? std::max(clockLocked() + m_offset, 0.0) : m_startTime;
}

double StreamPlayer::clockLocked() const
{
    if (!m_clockValid)
        return m_firstTime;
    if (!m_clockRunning)
        return m_clockTime;
    return m_clockTime + std::clamp(now() - m_clockStamp, 0.0, kClockSlack);
}

// The owner waits for the cleanup this sets off. Every wait in the decode loop is 100 ms at most,
// so one that starts just before the notify only ends late.
void StreamPlayer::stopDecoding()
{
    m_releasedAt = DecodePhase::milliseconds();
    m_decoderAllowed = false;
    m_changed.notify_all();
}

std::string StreamPlayer::decodeState()
{
    std::string state = "decode thread " + m_phase.describe();
    std::string threads = m_watch ? m_watch->states() : std::string();
    if (!threads.empty())
        state += "; " + threads;
    return state;
}

void StreamPlayer::setUpAgain()
{
    std::lock_guard<std::mutex> locker(m_lock);
    m_decoderAllowed = true;
    ++m_setUpAgains;
    m_changed.notify_all();
}

bool StreamPlayer::videoFrame(Present::VideoFrame& frame)
{
    std::lock_guard<std::mutex> locker(m_lock);
    ++m_screenCalls;
    if (m_options.trace) {
        if (!m_screenWatched) {
            m_screenWatched = true;
            m_watch->watch("screen", ThreadWatch::current());
        }
        double time = now();
        if (m_lastScreenCall > 0 && time - m_lastScreenCall > kScreenGap) {
            ++m_screenGaps;
            m_longestScreenGap = std::max(m_longestScreenGap, time - m_lastScreenCall);
        }
        m_lastScreenCall = time;
    }
    if (m_decoderDown || !m_lease) {
        m_changed.notify_all();
        return false;
    }
    // A stream with no video, audio_only on Twitch, leaves the box empty.
    if (m_hasAudio && !m_hasVideo)
        return false;
    // The latest picture that's due, or while nothing is up yet, the first there is.
    size_t take = m_picker.pick(
        m_ready.size(), [&](size_t index) { return m_ready[index].time; }, clockLocked(), m_clockRunning, m_shown >= 0, now());
    int chosen = -1;
    double chosenTime = 0;
    for (size_t index = 0; index < take; ++index) {
        if (chosen >= 0) {
            m_freeTextures.push_back(chosen);
            ++m_droppedCount;
            ++m_droppedTotal;
            ++m_framesDropped;
        }
        chosen = m_ready.front().texture;
        chosenTime = m_ready.front().time;
        m_ready.pop_front();
    }
    if (chosen >= 0) {
        if (m_shown >= 0)
            m_freeTextures.push_back(m_shown);
        m_shown = chosen;
        ++m_shownCount;
        ++m_framesShown;
        if (m_clockRunning) {
            double offset = std::fabs(chosenTime - clockLocked());
            ++m_offsets;
            m_offsetTotal += offset;
            m_offsetWorst = std::max(m_offsetWorst, offset);
        }
        m_changed.notify_all();
        // The first picture past the next mark, and how far it is from the clock when it goes up.
        auto mark = std::find_if(m_marks.begin(), m_marks.end(), [](const Mark& mark) { return !mark.seen; });
        if (mark != m_marks.end() && chosenTime >= mark->time - kPictureLead) {
            mark->seen = true;
            if (m_options.trace) {
                double clock = clockLocked();
                trace("ad: first picture past the %s mark at %.3f s, clock %.3f s, %+.0f ms from it", mark->ad ? "ad" : "live",
                    chosenTime, clock, (chosenTime - clock) * 1000);
            }
        }
    }
    yuv_texture_t* texture = m_shown >= 0 ? m_lease->texture(m_shown) : nullptr;
    if (!texture)
        return false;
    frame.luma = &texture->yTex;
    frame.chroma = &texture->uvTex;
    frame.width = static_cast<int>(m_pictureWidth);
    frame.height = static_cast<int>(m_pictureHeight);
    frame.matrix = m_pictureMatrix;
    frame.fullRange = m_pictureFull;
    return true;
}

void StreamPlayer::takeLookLocked(const std::vector<uint8_t>& sps)
{
    H264::SequenceInfo info;
    if (!sps.empty() && H264::sequenceInfo(sps.data(), sps.size(), info))
        Present::yuvLook(info.matrix, info.fullRange, m_pictureMatrix, m_pictureFull);
}

void StreamPlayer::decodeLoop()
{
    bool open = false;
    // Flushed at the end of a stream, or failed: it takes a new setup to decode more.
    bool spent = false;
    bool needKeyframe = true;
    // The SPS the decoder was set up with, and whether a unit from past an edge has come since
    // the last keyframe.
    std::vector<uint8_t> decoderSps;
    bool decoderAd = false;
    bool pastEdge = false;
    // Setting the decoder up again for the keyframe in front: flushed, and waiting for the clock to
    // get to it while the pictures flushed out show.
    bool restarting = false;
    bool flushed = false;
    // Since when the thread has waited for a texture while playing, and the screen's call count
    // then; -1 when it isn't waiting.
    double textureSince = -1;
    unsigned textureCalls = 0;
    const char* restartWhy = "";
    double flushStarted = 0;
    double flushMs = 0;
    size_t flushedPictures = 0;
    double drainStarted = 0;
    double drainMs = 0;
    double reopenStarted = 0;

    // A new session starts from the last keyframe at or before where it starts playing.
    bool seeking = true;
    // How long the last release waited for the decoder to end, for the log once decoding starts
    // again, since the app's threads can stop mid-line while it's away.
    long releaseWaited = -1;
    unsigned decodedSinceSkip = kCatchUpGap;

    FILE* dump = nullptr;
    unsigned dumped = 0;

    std::unique_lock<std::mutex> locker(m_lock);
    unsigned session = m_session;
    unsigned load = m_load;
    while (!m_quit) {
        // Each load gets a decoder of its own, taken at its first keyframe and given back at the
        // next load, and none is kept while nothing's loaded.
        if (load != m_load) {
            load = m_load;
            if (open) {
                closeDecoder(locker);
                open = false;
            }
            restarting = flushed = pastEdge = false;
            giveBackDecoder(locker);
            continue;
        }
        // Without the foreground the app can't reach the decoder, so it ends the moment a release
        // says so, and decoding waits for the foreground and then a keyframe. Without a lease the
        // owner says whether the app has it.
        if (!m_decoderAllowed || (!m_lease && !HardwareH264::shared().foreground())) {
            if (open) {
                closeDecoder(locker);
                open = false;
                releaseWaited = static_cast<long>(DecodePhase::milliseconds() - m_releasedAt);
            }
            restarting = flushed = pastEdge = false;
            needKeyframe = true;
            m_phase.set(DecodePhase::WaitingForForeground);
            m_changed.wait_for(locker, std::chrono::milliseconds(50));
            continue;
        }
        if (session != m_session) {
            session = m_session;
            needKeyframe = true;
            seeking = true;
            m_catchUpArmed = false;
            // A decoder that's been flushed takes a new setup before it decodes again.
            spent = spent || flushed;
            restarting = flushed = pastEdge = false;
        }
        if (m_state == State::Error) {
            m_videoUnits.clear();
            m_phase.set(DecodePhase::Stopped);
            m_changed.wait_for(locker, std::chrono::milliseconds(50));
            continue;
        }

        // The pictures held back to reorder come out once the stream has ended and its last unit
        // has gone in.
        if (open && !spent && m_ended && m_videoUnits.empty()) {
            m_captions.flush();
            m_phase.set(DecodePhase::Flushing);
            locker.unlock();
            m_lease->flush();
            locker.lock();
            m_phase.set(DecodePhase::Working);
            collectPictures();
            spent = true;
            continue;
        }

        if (open && !spent && m_freeTextures.empty() && m_clockRunning) {
            double clock = clockLocked();
            while (m_ready.size() > 1 && m_ready.front().time < clock - kStale) {
                m_freeTextures.push_back(m_ready.front().texture);
                m_ready.pop_front();
                ++m_droppedCount;
                ++m_droppedTotal;
                ++m_framesDropped;
            }
        }
        if (m_videoUnits.empty() || (open && !spent && m_freeTextures.empty())) {
            bool forTexture = !m_videoUnits.empty();
            m_phase.set(forTexture ? DecodePhase::WaitingForTexture : DecodePhase::WaitingForUnit);
            // Only the screen and the running clock hand textures back, so a stream the screen never
            // calls for, paused or held, waits for good with the decoder: give the decoder back and
            // fail the load once that lasts.
            bool starved = open && !spent && m_freeTextures.empty();
            if (!starved || m_screenCalls != textureCalls) {
                textureSince = starved ? now() : -1;
                textureCalls = m_screenCalls;
            } else if (textureSince < 0) {
                textureSince = now();
            } else if (m_options.textureWait > 0 && now() - textureSince > m_options.textureWait) {
                double waited = now() - textureSince;
                bool paused = m_paused;
                textureSince = -1;
                closeDecoder(locker);
                open = false;
                giveBackDecoder(locker);
                failLocked(0, std::string(), std::string(), "no texture back from the screen");
                locker.unlock();
                log("the decode thread waited %.1f s for a texture with no call from the screen, %s, so it gave the decoder back and the load fails (PLAYER_TEXTURE_WAIT=<s>, 0 waits on)",
                    waited, paused ? "paused" : "playing");
                locker.lock();
                continue;
            }
            m_changed.wait_for(locker, std::chrono::milliseconds(50));
            continue;
        }
        textureSince = -1;

        if (seeking && m_offsetKnown) {
            double target = m_startTime - m_offset;
            auto later = std::find_if(m_videoUnits.begin() + 1, m_videoUnits.end(), [](const VideoUnit& unit) { return unit.keyframe; });
            if (later != m_videoUnits.end() && later->time <= target) {
                m_videoUnits.erase(m_videoUnits.begin(), later);
                continue;
            }
            if (m_videoUnits.front().keyframe && m_videoUnits.front().time > target)
                seeking = false;
        }

        VideoUnit& front = m_videoUnits.front();
        if (front.edge) {
            front.edge = false;
            pastEdge = true;
        }
        // While pictures come out late, a picture nothing refers to is the one that costs nothing to
        // lose. Nothing else changes for the decoder, since frame_num only moves on after a
        // reference picture.
        if (!front.keyframe && !front.reference && !needKeyframe && m_catchUpArmed && decodedSinceSkip >= kCatchUpGap) {
            m_catchUpArmed = false;
            decodedSinceSkip = 0;
            ++m_catchUpSkips;
            m_videoUnits.pop_front();
            continue;
        }
        bool behind = m_clockRunning && front.time < clockLocked() - kBehind;
        if (!front.keyframe && (needKeyframe || behind)) {
            if (behind && !needKeyframe) {
                needKeyframe = true;
                ++m_skips;
            }
            m_videoUnits.pop_front();
            continue;
        }

        // A keyframe of a new size sets the decoder up again, and past an edge so does one with an
        // SPS of its own, since a running H264DEC session isn't known to take a new profile, order
        // count type or reorder count.
        if (front.keyframe && open && !spent && !restarting) {
            bool newSize = front.width && (front.width != m_pictureWidth || front.height != m_pictureHeight);
            bool newSps = pastEdge && !front.sps.empty() && !decoderSps.empty() && front.sps != decoderSps;
            if (newSize || (newSps && m_options.spsRestart)) {
                restarting = true;
                restartWhy = newSize ? "a new size" : "a new SPS";
            } else if (newSps) {
                decoderSps = front.sps;
                takeLookLocked(decoderSps);
                std::string summary = describeSps(front.sps);
                if (m_options.trace)
                    trace("%s: a new SPS at %.3f s goes to the running decoder: %s", front.ad || decoderAd ? "ad" : "edge",
                        front.time, summary.c_str());
                decoderAd = front.ad;
            }
            pastEdge = false;
        }
        if (restarting && open) {
            // The pictures the decoder holds back come out first, and show until the clock gets to
            // the keyframe.
            if (!flushed) {
                flushStarted = now();
                m_phase.set(DecodePhase::Flushing);
                locker.unlock();
                m_lease->flush();
                locker.lock();
                m_phase.set(DecodePhase::Working);
                size_t before = m_ready.size();
                collectPictures();
                flushedPictures = m_ready.size() - std::min(before, m_ready.size());
                flushed = true;
                drainStarted = now();
                flushMs = (drainStarted - flushStarted) * 1000;
                continue;
            }
            double edgeTime = front.time - kPictureLead;
            if (m_clockValid && clockLocked() < edgeTime) {
                int wait = static_cast<int>((edgeTime - clockLocked()) * 1000);
                m_phase.set(DecodePhase::WaitingForClock);
                m_changed.wait_for(locker, std::chrono::milliseconds(std::clamp(wait, 1, 50)));
                continue;
            }
            reopenStarted = now();
            drainMs = (reopenStarted - drainStarted) * 1000;
            closeDecoder(locker);
            open = false;
            flushed = false;
            continue;
        }

        if (front.keyframe && (!open || spent)) {
            if (!front.width || !front.height) {
                m_videoUnits.pop_front();
                continue;
            }
            if (open) {
                closeDecoder(locker);
                open = false;
                continue;
            }
            uint32_t width = front.width;
            uint32_t height = front.height;
            H264::SequenceInfo sequence;
            bool sequenceKnown = !front.sps.empty() && H264::sequenceInfo(front.sps.data(), front.sps.size(), sequence);
            // openDecoder() lets go of m_lock, and a load then clears the queue front sits in.
            std::vector<uint8_t> sps = front.sps;
            bool ad = front.ad;
            double at = front.time;
            int opened = openDecoder(locker, width, height);
            if (opened < 0) {
                failLocked(0, m_url, "", "the video decoder didn't start");
                m_videoUnits.clear();
                restarting = false;
                continue;
            }
            if (!opened)
                continue;
            open = true;
            spent = false;
            decoderSps = sps;
            takeLookLocked(decoderSps);
            pastEdge = false;
            bool again = restarting;
            const char* what = ad || decoderAd ? "ad" : "edge";
            decoderAd = ad;
            restarting = false;
            std::string summary = describeSps(sps);
            locker.unlock();
            if (releaseWaited >= 0)
                log("release waited %ld ms for the decoder to end", releaseWaited);
            releaseWaited = -1;
            if (sequenceKnown)
                log("decoding %ux%u, profile %u level %u.%u, constraints 0x%02x, %u refs, order count type %u, reorder %d", width,
                    height, sequence.profile, sequence.level / 10, sequence.level % 10, sequence.constraints, sequence.refs,
                    sequence.orderType, sequence.reorder);
            else
                log("decoding %ux%u", width, height);
            if (again && m_options.trace)
                trace("%s: decoder set up again at %.3f s for %s, %s: flush %.1f ms gave %zu pictures, %.0f ms to the edge, "
                      "closed and set up in %.1f ms",
                    what, at, restartWhy, summary.c_str(), flushMs, flushedPictures, drainMs, (now() - reopenStarted) * 1000);
            locker.lock();
            continue;
        }

        int texture = m_freeTextures.front();
        m_freeTextures.pop_front();
        m_textureSession[texture] = session;
        VideoUnit unit = std::move(front);
        m_videoUnits.pop_front();
        ++decodedSinceSkip;
        if (unit.data.size() > kMaxUnit) {
            m_freeTextures.push_back(texture);
            needKeyframe = true;
            locker.unlock();
            log("skipped a %zu-byte access unit, over the decoder's %zu", unit.data.size(), kMaxUnit);
            locker.lock();
            continue;
        }
        locker.unlock();
        if (!m_options.dumpPath.empty() && dumped < kDumpUnits && dumpUnit(dump, unit))
            ++dumped;
        m_phase.set(DecodePhase::Decoding);
        int result = m_lease->decode(unit.data.data(), unit.data.size(), texture, unit.time);
        m_phase.set(DecodePhase::Working);
#ifdef __WIIU__
        wiiu_threads_video_picture();
#endif
        locker.lock();
        if (result == WIIU_DECODER_NO_PICTURE)
            m_freeTextures.push_front(texture);
        else if (result == WIIU_DECODER_NOT_NOW) {
            // Turned down by a release, or after one that gave up with the decoder in use, so the
            // decoder gets set up again at the next keyframe.
            m_freeTextures.push_front(texture);
            spent = true;
            needKeyframe = true;
        } else if (result) {
            // What the decoder holds after a failure can't be trusted, the texture included, so it
            // gets set up again at the next keyframe.
            spent = true;
            needKeyframe = true;
            locker.unlock();
            log("a %s didn't decode, 0x%x", unit.keyframe ? "keyframe" : "frame", static_cast<unsigned>(result));
            locker.lock();
        } else if (unit.keyframe)
            needKeyframe = false;
        collectPictures();
    }
    if (open)
        closeDecoder(locker);
    giveBackDecoder(locker);
    m_phase.set(DecodePhase::Stopped);
    if (dump)
        fclose(dump);
}

// Appends a unit to the dump, opening it first if it isn't yet: "PLAYERUNITS1\n", then for each unit
// its size, keyframe flag, picture width and height as 32-bit words and its time as a double, all
// big-endian, followed by its bytes. On the decode thread, outside the lock.
bool StreamPlayer::dumpUnit(FILE*& dump, const VideoUnit& unit)
{
    if (!dump) {
        dump = fopen(m_options.dumpPath.c_str(), "wb");
        if (!dump) {
            log("can't write %s", m_options.dumpPath.c_str());
            m_options.dumpPath.clear();
            return false;
        }
        fputs("PLAYERUNITS1\n", dump);
    }
    uint32_t words[4] = { static_cast<uint32_t>(unit.data.size()), unit.keyframe ? 1u : 0u, unit.width, unit.height };
    fwrite(words, sizeof(words), 1, dump);
    fwrite(&unit.time, sizeof(unit.time), 1, dump);
    return fwrite(unit.data.data(), 1, unit.data.size(), dump) == unit.data.size();
}

int StreamPlayer::openDecoder(std::unique_lock<std::mutex>& locker, uint32_t width, uint32_t height)
{
    if (!m_lease) {
        // A new load or the end gives up the wait, and the loop's next turn sees to it.
        unsigned load = m_load;
        auto moved = [this, load] { return m_quit || m_load != load; };
        m_phase.set(DecodePhase::WaitingForLease);
        locker.unlock();
        HardwareH264::Holder& holder = *this;
        auto lease = HardwareH264::shared().take(holder, kLeaseWait, [this, &moved] {
            std::lock_guard<std::mutex> locker(m_lock);
            return moved();
        });
        locker.lock();
        if (!lease && moved())
            return 0;
        if (!lease) {
            locker.unlock();
            log("another player kept the video decoder");
            locker.lock();
            return -1;
        }
        m_lease = std::move(lease);
    }
    m_phase.set(DecodePhase::SettingUp);
    unsigned setUpAgains = m_setUpAgains;
    locker.unlock();
    int result = m_lease->setup(static_cast<int>(width), static_cast<int>(height), kTextures, kMaxUnit);
    locker.lock();
    m_phase.set(DecodePhase::Working);
    if (result) {
        // An acquire that came during the setup may have followed the release that turned it down,
        // so it goes again. A release that came before the lease did never reached this player, so
        // it waits for the acquire, which does. setUpAgain() takes m_lock, so it can't come between
        // these.
        if (m_setUpAgains != setUpAgains)
            return 0;
        if (!HardwareH264::shared().foreground()) {
            m_decoderAllowed = false;
            return 0;
        }
        return -1;
    }
    m_freeTextures.clear();
    for (int texture = 0; texture < kTextures; ++texture)
        m_freeTextures.push_back(texture);
    std::fill(m_textureSession.begin(), m_textureSession.end(), 0);
    m_ready.clear();
    m_shown = -1;
    m_pictureWidth = width;
    m_pictureHeight = height;
    m_decoderDown = false;
    return 1;
}

void StreamPlayer::closeDecoder(std::unique_lock<std::mutex>& locker)
{
    m_phase.set(DecodePhase::Closing);
    m_decoderDown = true;
    // The screen's frames run one after another, each waiting for the GPU to finish before it
    // returns, so a call that finds the decoder down means the frame that last drew a picture is
    // done with it. No call for a tenth of a second means the screen isn't drawing video at all.
    // Without the foreground the screen draws nothing, and a release is waiting.
    unsigned calls = m_screenCalls;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
    while (m_decoderAllowed && m_screenCalls == calls && std::chrono::steady_clock::now() < deadline)
        m_changed.wait_until(locker, deadline);
    m_freeTextures.clear();
    m_ready.clear();
    m_shown = -1;
    m_pictureWidth = 0;
    m_pictureHeight = 0;
    locker.unlock();
    m_lease->cleanup();
    locker.lock();
    m_phase.set(DecodePhase::Working);
    m_changed.notify_all();
}

// With the decoder closed. The lease comes off under m_lock, so the screen's thread never finds it
// half gone, and goes back outside it, since giving it back waits for any release or acquire the
// owner is calling this player from, and setUpAgain() takes m_lock.
void StreamPlayer::giveBackDecoder(std::unique_lock<std::mutex>& locker)
{
    if (!m_lease)
        return;
    m_phase.set(DecodePhase::GivingBack);
    m_decoderDown = true;
    auto lease = std::move(m_lease);
    locker.unlock();
    lease.reset();
    locker.lock();
    m_phase.set(DecodePhase::Working);
    // The next lease hears about the foreground from HardwareH264, or finds out at setup. Set only
    // once the lease is back, since a release can still reach this player until then.
    m_decoderAllowed = true;
}

// Takes the pictures the decoder put out, in time order, and gives back the textures of any left
// over from an earlier session and of any from before where this one starts playing, which only
// got decoded for the pictures after them.
void StreamPlayer::collectPictures()
{
    double target = m_offsetKnown ? m_startTime - m_offset - kPictureLead : -std::numeric_limits<double>::infinity();
    int texture;
    double time;
    while (m_lease->takeOutput(&texture, &time)) {
        if (texture < 0 || texture >= kTextures)
            continue;
        if (m_textureSession[texture] != m_session || time < target) {
            m_freeTextures.push_back(texture);
            continue;
        }
        auto at = m_ready.end();
        while (at != m_ready.begin() && std::prev(at)->time > time)
            --at;
        m_ready.insert(at, { texture, time });
        if (m_catchUp && m_clockRunning && time < clockLocked() - kCatchUp)
            m_catchUpArmed = true;
    }
    m_changed.notify_all();
}

void StreamPlayer::audioLoop()
{
    std::unique_ptr<AudioDecoder> decoder;
    const char* decoderName = "AAC";
    // Whether this decoder's first PCM has been logged.
    bool pcmSaid = false;
    std::vector<AudioFrame> frames;
    AudioOutput output;
    bool outputOpen = false;
    bool outputPlaying = false;
    uint32_t rate = 0;
    uint32_t channels = 0;
    Audio::Layout layout;
    double appliedVolume = -1;
    // The tap this output's frames go to as well, and whether it has to hear the output is new.
    // It takes stereo, so a layout past that goes to it folded.
    std::shared_ptr<AudioTap> tap;
    bool tapFresh = false;
    std::vector<int16_t> tapStereo;
    // Samples decoded and placed, and how many frames of them have gone to the output.
    std::vector<int16_t> pcm;
    size_t pcmDone = 0;
    // The last unit's samples in the decoder's layout, which AX's rows fold, and what they are.
    std::vector<int16_t> decoded;
    uint32_t decodedRate = 0;
    uint32_t decodedChannels = 0;
    Audio::Layout decodedLayout;
    // A decoded unit in a new rate or layout, waiting for the output to play out what it has.
    AudioUnit heldUnit;
    bool holding = false;
    // The stream time the output's first frame plays at. Without audio the clock runs on the
    // system's time instead, from here.
    double base = 0;
    bool baseSet = false;
    // Whether this session's audio has started, and so whether a new base starts at the frame in
    // hand rather than where the session's media does.
    bool sessionAudio = false;
    unsigned silentUnits = 0;
    double wallLast = 0;
    AudioFeed::StuckWatch stuckWatch;
    // Set when the voices never moved again after the restarts: the sound goes unplayed till the next
    // session, and the clock runs on the system's time.
    bool audioOff = false;
    // Set when the sound has all played and the video runs on past it: the clock runs on the
    // system's time to the demuxed end.
    bool audioSpent = false;
    AudioFeed::OpenSettle openSettle;
    unsigned decodeFailures = 0;
    unsigned underrunsSeen = 0;
    double statsAt = now();

    // Set by a decodeUnit whose decoder didn't open, for the load to fail with.
    std::string openFailure;
    auto decodeUnit = [&](const AudioUnit& unit) {
        openFailure.clear();
        if (unit.opensDecoder) {
            decoderName = codecLabel(unit.codec);
            decoder = std::make_unique<AudioDecoder>();
            decoder->keepLayout(true);
            // A surround TV keeps every channel on its own voice, and the GamePad gets its fold
            // beside them.
            if (Audio::Output::tvMode() != Audio::TvSurround || !Audio::tvSurroundFromEnvironment())
                decoder->foldLoud(Audio::LoudnessSettings::fromEnvironment());
            else
                decoder->gamePadFold(Audio::LoudnessSettings::fromEnvironment());
            pcmSaid = false;
            if (decoder->open(unit.codec, unit.config))
                log("audio: %s decoder open", decoderName);
            else {
                log("the %s decoder didn't open: %s", decoderName, decoder->error().c_str());
                openFailure = std::string("the ") + decoderName + " decoder didn't open: " + decoder->error();
                decoder.reset();
            }
        }
        frames.clear();
        bool ok = decoder && decoder->decode(unit.data.data(), unit.data.size(), AudioFrame::NoPts, frames);
        if (decoder && !ok && ++decodeFailures <= 5)
            log("an %s frame didn't decode: %s", decoderName, decoder->error().c_str());
        decodedRate = decoder ? decoder->sampleRate() : 0;
        decodedChannels = decoder ? decoder->channels() : 0;
        decodedLayout = decoder ? decoder->layout() : Audio::Layout();
        decoded.clear();
        for (auto& frame : frames) {
            if (frame.channels == decodedChannels && frame.sampleRate == decodedRate && frame.layout == decodedLayout)
                interleave(frame, decoded);
        }
        return ok;
    };

    // A call into the hardware decoder that stops answering while the app has the foreground fails
    // the load, since its thread can't be freed. PLAYER_DECODE_WAIT=<s> sets the bound, 0 waits on.
    DecoderWatch decoderWatch;
    // How long the loop waits between passes with no data coming, and what its waits ended on.
    const unsigned feedBackstop = AudioFeed::backstopFromEnvironment();
    AudioFeed::WaitCount waitCount;
    const double decodeBound = DecoderWatch::boundFromEnvironment();
    // A line a second at most, when passes came late or the output ran dry. AUDIO_FEED_WATCH=0 is off.
    FeedWatch feedWatch;
    const char* watchSetting = getenv("AUDIO_FEED_WATCH");
    const bool watchFeed = !watchSetting || atoi(watchSetting) != 0;

    std::unique_lock<std::mutex> locker(m_lock);
    unsigned session = m_session;
    while (!m_quit) {
        if (session != m_session) {
            session = m_session;
            locker.unlock();
            output.close();
            decoder.reset();
            // What the graph hasn't read yet is from before the seek or the load.
            if (tap)
                tap->restart();
            locker.lock();
            outputOpen = false;
            outputPlaying = false;
            pcm.clear();
            pcmDone = 0;
            holding = false;
            baseSet = false;
            sessionAudio = false;
            silentUnits = 0;
            underrunsSeen = 0;
            audioOff = false;
            audioSpent = false;
            stuckWatch.rearm(now());
            openSettle.changed(now());
            continue;
        }

        // Where the page asked playing to start, in the stream's seconds. Audio before it is cut.
        double target = m_offsetKnown ? m_startTime - m_offset : 0;
        if (!baseSet && !m_hasAudio && m_hasVideo && m_offsetKnown && m_firstTime >= 0) {
            base = std::max(m_firstTime, target);
            baseSet = true;
            wallLast = now();
            m_clockTime = base;
        }

        if (tap != m_tap) {
            tap = m_tap;
            tapFresh = true;
            bool taken = tap != nullptr;
            locker.unlock();
            log("audio: %s", taken ? "a Web Audio graph takes the audio, the voices go quiet" : "the audio is back on the voices");
            locker.lock();
            continue;
        }
        double volume = m_muted ? 0 : m_volume;
        double outputVolume = tap ? 0 : volume;
        if (outputOpen && outputVolume != appliedVolume) {
            output.setVolume(static_cast<float>(outputVolume));
            appliedVolume = outputVolume;
        }

        // The output gets as much as it has room for, decoding a frame whenever what's decoded has
        // all gone to it.
        bool stale = false;
        while (!m_quit && m_state != State::Error) {
            if (audioOff) {
                m_audioUnits.clear();
                pcm.clear();
                pcmDone = 0;
                holding = false;
                break;
            }
            if (outputOpen && pcmDone * channels < pcm.size()) {
                size_t frames = pcm.size() / channels - pcmDone;
                locker.unlock();
                uint64_t at = output.written();
                size_t took = output.write(pcm.data() + pcmDone * channels, frames);
                if (tap) {
                    if (tapFresh)
                        tap->restart();
                    tapFresh = false;
                    const int16_t* tapped = pcm.data() + pcmDone * channels;
                    uint32_t tappedChannels = channels;
                    if (!layout.plain()) {
                        tapStereo.resize(took * 2);
                        layout.fold(tapped, took, tapStereo.data(), output.lfeMixed());
                        tapped = tapStereo.data();
                        tappedChannels = 2;
                    }
                    tap->write(at, tapped, took, rate, tappedChannels, static_cast<float>(volume));
                }
                locker.lock();
                pcmDone += took;
                if (session != m_session) {
                    stale = true;
                    break;
                }
                if (took < frames)
                    break;
                continue;
            }
            if (holding ? output.queued() > 0 : m_audioUnits.empty() || (outputOpen && !output.space()))
                break;
            if (!outputOpen && !openSettle.mayOpen(now()))
                break;
            AudioUnit unit;
            bool ok = true;
            if (holding) {
                unit = std::move(heldUnit);
                holding = false;
                locker.unlock();
            } else {
                unit = std::move(m_audioUnits.front());
                m_audioUnits.pop_front();
                locker.unlock();
                ok = decodeUnit(unit);
            }
            bool changed = outputOpen && (decodedRate != rate || decodedChannels != channels || decodedLayout != layout);
            // Opening the output again drops what it has queued, so a new rate or layout waits for
            // that to play out.
            if (ok && !decoded.empty() && changed && output.queued() > 0) {
                locker.lock();
                if (session != m_session) {
                    stale = true;
                    break;
                }
                heldUnit = std::move(unit);
                holding = true;
                break;
            }
            bool reopen = ok && !decoded.empty() && (!outputOpen || changed);
            // Where the old output played out to, for the new one to carry on from.
            double carried = reopen && outputOpen ? base + static_cast<double>(output.written()) / rate : -1;
            bool opened = reopen && output.open(decodedRate, decodedLayout);
            if (reopen && !opened)
                log("the audio output didn't open: %s", output.error().c_str());
            else if (ok && !decoded.empty() && !pcmSaid) {
                pcmSaid = true;
                log("audio: %s PCM at %u Hz, %u ch (%s), out to the voices", decoderName, decodedRate, decodedChannels,
                    decodedLayout.names().c_str());
            }
            if (opened && decoder && decoder->folded())
                log("audio: %s", decoder->foldNote().c_str());
            locker.lock();
            if (session != m_session) {
                stale = true;
                break;
            }
            if (reopen && !opened) {
                failLocked(0, m_url, "", "the audio output didn't open: " + output.error());
                break;
            }
            if (!openFailure.empty()) {
                failLocked(0, m_url, "", openFailure);
                break;
            }
            // A frame that doesn't decode leaves a gap, which the next one fills with silence.
            if (!ok || decoded.empty() || !decodedChannels) {
                if (!baseSet && ++silentUnits >= kSilentUnits) {
                    failLocked(0, m_url, "", "the audio didn't decode");
                    break;
                }
                continue;
            }
            silentUnits = 0;
            if (reopen) {
                outputOpen = true;
                outputPlaying = false;
                appliedVolume = -1;
                tapFresh = true;
                rate = decodedRate;
                channels = decodedChannels;
                layout = decodedLayout;
                baseSet = baseSet && carried >= 0;
                if (baseSet)
                    base = carried;
            }
            if (!baseSet) {
                // A session starts where its media does, so audio that starts after the first
                // picture, the way an ad's does by 146 ms, gets silence in front.
                double from = std::max(m_firstTime, target);
                base = !sessionAudio && unit.time > from && unit.time - from <= kAudioLongestGap ? from : std::max(unit.time, target);
                sessionAudio = true;
                baseSet = true;
                m_clockTime = base;
            }

            // Where this frame's first sample belongs against where the next one written goes, in
            // frames from base.
            size_t frames = decoded.size() / channels;
            int64_t gap = std::llround((unit.time - base) * rate) - static_cast<int64_t>(output.written());
            pcm.clear();
            pcmDone = 0;
            if (AudioFeed::fillsGap(gap, rate)) {
                pcm.assign(static_cast<size_t>(gap) * channels, 0);
                ++m_gaps;
                if (unit.ad)
                    ++m_adHoles;
            }
            size_t cut = AudioFeed::cutFrames(gap, rate, frames);
            if (pcm.empty() && !cut)
                pcm.swap(decoded);
            else
                pcm.insert(pcm.end(), decoded.begin() + cut * channels, decoded.end());
        }
        if (stale)
            continue;

        if (baseSet) {
            double time = now();
            if (m_hasAudio && outputOpen && !audioSpent) {
                uint64_t played = output.played();
                m_clockTime = base + static_cast<double>(played) / rate;
                if (tap && !tapFresh)
                    tap->played(played);
                // A voice that stops moving while it plays holds the clock and the pictures still,
                // with audio queued, which no stall catches.
                bool watching = outputPlaying && HardwareH264::shared().foreground() && !output.held() && output.queued();
                auto act = stuckWatch.look(watching, played, time);
                if (act != AudioFeed::StuckWatch::Act::Wait) {
                    bool giveUp = act == AudioFeed::StuckWatch::Act::GiveUp;
                    std::string voices = output.describe();
                    double at = currentTimeLocked();
                    double queued = static_cast<double>(output.queued()) / rate;
                    locker.unlock();
                    unsigned closed = AudioOutput::closeLeftOpen();
                    char sections[64] = "";
                    if (closed)
                        snprintf(sections, sizeof(sections), ", %u AX user sections left open closed", closed);
                    if (giveUp)
                        log("the audio stopped moving at %.2f s again after %u restarts, so it plays on without sound till the next seek, "
                            "the clock on the system's time%s (%s)",
                            at, PlayerTuning::kAudioStuckRestarts, sections, voices.c_str());
                    else
                        log("the audio stopped moving at %.2f s with %.2f s of it queued, so it starts again%s (%s)", at, queued, sections,
                            voices.c_str());
                    output.close();
                    locker.lock();
                    outputOpen = false;
                    outputPlaying = false;
                    pcm.clear();
                    pcmDone = 0;
                    if (giveUp)
                        audioOff = true;
                    else {
                        baseSet = false;
                        stuckWatch.restart(time);
                    }
                    continue;
                }
            } else if ((!m_hasAudio || audioOff || audioSpent) && m_state == State::Playing)
                m_clockTime += time - wallLast;
            wallLast = time;
            m_clockStamp = time;
            m_clockValid = true;
            markLocked(m_clockTime);

            double end = m_hasAudio ? m_audioEnd : m_demuxedEnd;
            bool picture = (m_hasAudio && !m_hasVideo) || !m_ready.empty() || m_shown >= 0;
            double waited = m_stallStart > 0 ? now() - m_stallStart : 0;
            double wanted = m_state == State::Buffering ? edgeWait(m_resumeAhead, waited, kStartAhead, kCushionSlack) : kStartAhead;
            bool enough = picture && (m_ended || end - m_clockTime >= wanted);
            if (m_state == State::Loading && enough)
                m_state = m_paused ? State::Ready : State::Playing;
            else if (m_state == State::Buffering && enough) {
                m_state = m_paused ? State::Paused : State::Playing;
                bool ranOut = m_resumeAhead > 0 && end - m_clockTime < m_resumeAhead - kCushionSlack;
                if (m_options.trace && m_stallStart > 0)
                    trace("stall over after %.0f ms with %.1f s ahead%s", waited * 1000, end - m_clockTime,
                        ranOut ? ", the wait for the edge's cushion ran out" : "");
                m_stallStart = 0;
                m_resumeAhead = 0;
            } else if (m_state == State::Playing) {
                bool more = !m_audioUnits.empty() || pcmDone * channels < pcm.size() || holding;
                double queued = m_hasAudio && !audioOff ? (outputOpen ? static_cast<double>(output.queued()) / rate : 0) : end - m_clockTime;
                if (!more && queued < kAudioLow) {
                    if (!m_ended) {
                        m_state = State::Buffering;
                        ++m_stalls;
                        m_stallStart = now();
                        // At the edge segments come as fast as they play, so what's ahead only
                        // grows while it waits.
                        double cushion = m_stream->edgeCushion();
                        m_resumeAhead = m_options.edgeCushion ? cushion : 0;
                        if (m_options.trace)
                            trace("stall at %.1f s: the audio ran dry, the last segment came in %.1f s ago, %s, waits for %.1f s ahead",
                                currentTimeLocked(), m_lastChunkAt > 0 ? m_stallStart - m_lastChunkAt : 0.0,
                                cushion > 0 ? "at the live edge" : "not at the edge", std::max(kStartAhead, m_resumeAhead - kCushionSlack));
                    } else if (queued <= 0) {
                        if (m_hasAudio && m_hasVideo && m_clockTime < m_demuxedEnd)
                            audioSpent = true;
                        else {
                            m_state = State::Ended;
                            m_paused = true;
                        }
                    }
                }
            }
            if (m_state == State::Ready || m_state == State::Paused || m_state == State::Playing)
                m_presenting = true;
        }

        bool playing = m_state == State::Playing;
        bool sounding = playing && !audioSpent;
        if (outputOpen && sounding != outputPlaying) {
            if (sounding)
                output.play();
            else
                output.pause();
            outputPlaying = sounding;
        }
        m_clockRunning = baseSet && (m_hasAudio && !audioSpent ? outputPlaying : playing);
        m_health.publish(playing, m_hasAudio, m_hasVideo, outputOpen ? output.queued() : 0, rate / 10, m_ready.size(),
            outputOpen ? output.underruns() : 0, m_droppedTotal);

        if (watchFeed && outputPlaying) {
            double time = now();
            feedWatch.pass(time, static_cast<double>(output.queued()) / rate, output.underruns());
            std::string late = feedWatch.take(time);
            if (!late.empty()) {
                locker.unlock();
                log("audio: %s", late.c_str());
                locker.lock();
            }
        } else
            feedWatch.pause();

        if (m_lease) {
            uint32_t callStarted = 0;
            bool inCall = HardwareH264::shared().callRunning(callStarted);
            auto act = decoderWatch.look(inCall, HardwareH264::shared().foreground(), callStarted, DecodePhase::milliseconds(), decodeBound);
            if (act != DecoderWatch::Act::Wait) {
                bool stuck = act == DecoderWatch::Act::Stuck;
                uint32_t at = DecodePhase::milliseconds();
                std::string call = HardwareH264::shared().callState();
                std::string state = decodeState();
                if (stuck)
                    failLocked(0, m_url, "", "the video decoder stopped answering");
                locker.unlock();
                if (stuck)
                    log("the video decoder has been %s with the app in the foreground, over the %.1f s bound, so the load fails (%s; PLAYER_DECODE_WAIT=<s>, 0 waits on)",
                        call.c_str(), decodeBound, state.c_str());
                else
                    log("the video decoder call that stopped answering is back after %u ms", static_cast<unsigned>(at - decoderWatch.started()));
                locker.lock();
                continue;
            }
        }

        if (playing && now() - statsAt >= kStatsSeconds) {
            unsigned underruns = outputOpen ? output.underruns() : 0;
            char line[384];
            int length = snprintf(line, sizeof(line),
                "%u pictures shown, %u dropped, %u left out to catch up, %u skips to a keyframe, %u stalls, %u gaps filled, "
                "%u underruns, %.1f s ahead, %zu pictures ready, frame to audio %.1f ms on average, %.1f at worst",
                m_shownCount, m_droppedCount, m_catchUpSkips, m_skips, m_stalls, m_gaps, underruns - underrunsSeen,
                m_demuxedEnd - m_clockTime, m_ready.size(), m_offsets ? m_offsetTotal / m_offsets * 1000 : 0.0, m_offsetWorst * 1000);
            if (uint32_t throughput = m_stream->throughput(); throughput && length < static_cast<int>(sizeof(line)))
                snprintf(line + length, sizeof(line) - length, ", segments coming at %.1f Mbit/s", throughput / 1e6);
            m_shownCount = m_droppedCount = m_catchUpSkips = m_skips = m_stalls = m_gaps = m_offsets = 0;
            m_offsetTotal = m_offsetWorst = 0;
            underrunsSeen = underruns;
            statsAt = now();
            char waits[128];
            bool haveWaits = waitCount.take(waits, sizeof(waits));
            unsigned screenGaps = m_screenGaps;
            double longestScreenGap = m_longestScreenGap;
            m_screenGaps = 0;
            m_longestScreenGap = 0;
            locker.unlock();
            log("%s", line);
            if (haveWaits)
                log("audio: %s", waits);
            if (m_options.trace) {
                trace("waits over %.0f ms between the screen's calls for a picture: %u, the longest %.0f ms",
                    kScreenGap * 1000, screenGaps, longestScreenGap * 1000);
                trace("audio: %u position reads left out, %u outputs opened at AX's rate", output.ignoredReads(),
                    output.unresampledOpens());
#ifdef __WIIU__
                // Every thread's malloc, WebKit's too, takes longer the more free chunks it has to
                // look through, with interrupts off on its core the whole time. The count of them
                // needs a walk of the heap, which holds interrupts off too, so it takes
                // MEMORY_STATS_WALK=1.
                double inUse = wiiu_malloc_in_use() / 1048576.0, arena = wiiu_malloc_arena() / 1048576.0;
                struct wiiu_malloc_survey walked;
                if (wiiu_malloc_survey(&walked))
                    trace("heap: %u free chunks, %.1f MB free, %.1f MB in use, %.1f MB in all", static_cast<unsigned>(walked.freeChunks),
                        std::max(0.0, arena - inUse), inUse, arena);
                else
                    trace("heap: %.1f MB free, %.1f MB in use, %.1f MB in all", std::max(0.0, arena - inUse), inUse, arena);
#endif
#ifdef PLAYER_MALLOC_WINDOW
                if (wiiu_malloc_window) {
                    struct wiiu_malloc_window window { };
                    wiiu_malloc_window(&window);
                    static const char* const kinds[WIIU_MALLOC_KINDS] = { "malloc", "free", "realloc", "calloc", "memalign" };
                    char line[256];
                    int length = snprintf(line, sizeof(line), "allocations: %u in %.1f s; slowest (bytes) and over 1 ms:",
                        window.calls, window.window_ms / 1000.0);
                    for (int kind = 0; kind < WIIU_MALLOC_KINDS && length < static_cast<int>(sizeof(line)); ++kind) {
                        length += kind == WIIU_FREE
                            ? snprintf(line + length, sizeof(line) - length, ", %s %u us %u", kinds[kind], window.worst_us[kind],
                                  window.over_1ms[kind])
                            : snprintf(line + length, sizeof(line) - length, "%s %s %u us (%u) %u", kind ? "," : "", kinds[kind],
                                  window.worst_us[kind], window.worst_bytes[kind], window.over_1ms[kind]);
                    }
                    trace("%s", line);
                }
#endif
                for (auto& watched : m_watch->report())
                    trace("%s", watched.c_str());
            }
            locker.lock();
            continue;
        }

        // Frames in hand the ring had no room for, or the size of the unit that comes next.
        size_t pending = 0;
        if (outputOpen && channels) {
            pending = pcm.size() / channels - pcmDone;
            if (!pending && !m_audioUnits.empty())
                pending = pcm.size() / channels;
        }
        auto wait = AudioFeed::waitFor(playing, pending, pending ? output.space() : 0, rate, feedBackstop, PlayerTuning::kFeedBackstopIdle);
        bool timedOut = m_changed.wait_for(locker, std::chrono::milliseconds(wait.ms)) == std::cv_status::timeout;
        waitCount.ended(wait, timedOut);
    }
    locker.unlock();
    output.close();
}

} // namespace Media
