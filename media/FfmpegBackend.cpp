// The backend in FfmpegBackend.h.

#include "FfmpegBackend.h"

#include "AudioHandoff.h"

#include "AudioDecoder.h"
#include "AudioFeed.h"
#include "EndTrace.h"
#include "DecoderWatch.h"
#include "PcmConvert.h"
#include "PlayerTuning.h"
#include "PrimedFetcher.h"
#include "AudioOutput.h"
#include "audio/Output.h"
#include "AudioTap.h"
#include "CurlFetcher.h"
#include "CurlRangeFetcher.h"
#include "Demuxer.h"
#include "FakeVideo.h"
#include "FfmpegVideo.h"
#include "LeaseVideo.h"
#include "ReadAhead.h"
#include "Retry.h"
#include "SoftwareVideo.h"
#include "SupportAnswer.h"
#include "UrlLog.h"

extern "C" {
#include <libavcodec/codec_id.h>
#include <libavutil/aes.h>
#include <libavutil/mem.h>
}

#include <coreinit/debug.h>
#include <coreinit/time.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace Media {

namespace {

using namespace PlayerTuning;

// A file needs more, since one Range request blocks the reader for as long as its bytes take to come.
// After a stall it needs that again for each stall in the load, up to this much.
constexpr double kFileStartMost = 8;
// curl and OpenSSL's handshakes run on the stream's and the file's threads.
constexpr size_t kStackSize = 512 * 1024;
// The one on screen, the ones decoded ahead of it and the ones the decoder holds back to reorder,
// and the largest access unit, both what HardwareH264 sets aside.
constexpr int kTextures = HardwareH264::kTextures;
constexpr size_t kMaxUnit = HardwareH264::kMaxUnit;
// How long a load waits for the decoder while another player gives it back.
constexpr auto kLeaseWait = std::chrono::seconds(2);

// An audio codec as an HLS master's CODECS writes it that the audio side plays: the AAC that
// canPlayType answers for, and AC-3, E-AC-3, MP3, Opus and FLAC when their decoders are in.
bool audioCodecPlays(const std::string& codec)
{
    auto lookup = static_cast<bool (*)(AudioCodec)>(hasDecoder);
    if (isMp3Codec(codec))
        return lookup(AudioCodec::Mp3);
    return codecSupported(codec) || isSyncCodec(codec, lookup) || isFormatCodec(codec, lookup, true);
}

// HLS's AES-128: CBC over whole 16-byte blocks, then PKCS#7 padding off the end. On the console
// it's C, about 10 to 30 ms of the stream's thread per megabit.
bool decryptAes128(const uint8_t* key, const uint8_t* iv, std::vector<uint8_t>& data, std::string& error)
{
    if (data.empty() || data.size() % 16) {
        error = std::to_string(data.size()) + " bytes isn't whole blocks";
        return false;
    }
    std::unique_ptr<AVAES, void (*)(AVAES*)> aes(av_aes_alloc(), [](AVAES* aes) { av_free(aes); });
    if (!aes || av_aes_init(aes.get(), key, 128, 1) < 0) {
        error = "no AES context";
        return false;
    }
    uint8_t chain[16];
    std::copy(iv, iv + 16, chain);
    av_aes_crypt(aes.get(), data.data(), data.data(), static_cast<int>(data.size() / 16), chain, 1);
    uint8_t pad = data.back();
    if (!pad || pad > 16 || pad > data.size()
        || std::any_of(data.end() - pad, data.end(), [pad](uint8_t byte) { return byte != pad; })) {
        error = "the padding is wrong, so the key or IV is";
        return false;
    }
    data.resize(data.size() - pad);
    return true;
}
// For this long after a unit is left out, the screen takes each picture in turn while they're
// within kCatchUp of the clock instead of passing over the older ones.
constexpr double kCatchingUp = 1;
// The units still to go into the decoder that a ready picture has to be later than all of to go up,
// more than the pictures a stream puts between two it refers to.
constexpr size_t kOrderAhead = 4;
// A file that's opening logs what's come in this often.
constexpr double kOpenLogSeconds = 1;
// Audio units in a row that give no sound before the clock starts, after which the load fails:
// about 2 s of AAC.
constexpr unsigned kSilentUnits = 100;

double now()
{
    return static_cast<double>(OSTicksToMicroseconds(OSGetSystemTime())) / 1e6;
}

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

double megabytes(int64_t bytes)
{
    return static_cast<double>(bytes) / (1024 * 1024);
}

CurlFetcher::Options curlOptions(const FfmpegBackend::Options& options)
{
    CurlFetcher::Options fetcherOptions;
    fetcherOptions.caFile = options.caFile;
    fetcherOptions.proxy = options.proxy;
    fetcherOptions.userAgent = options.userAgent;
    // StreamPlayer's limits, which runs on real streams set: a request that goes 5 s without a byte is
    // better off tried again on a new connection.
    fetcherOptions.connectSeconds = 8;
    fetcherOptions.stallSeconds = 5;
    // StreamPlayer's sockets too: the console's 8 KB default window holds a LAN read to about
    // 0.7 MB/s. PLAYER_RECEIVE_BUFFER=0 leaves the system's.
    fetcherOptions.receiveBuffer = -1;
    if (const char* value = getenv("PLAYER_RECEIVE_BUFFER"))
        fetcherOptions.receiveBuffer = atoi(value);
    return fetcherOptions;
}

} // namespace

FfmpegBackend::FfmpegBackend(Options options)
    : FfmpegBackend(options, std::make_unique<CurlFetcher>(curlOptions(options)),
          std::make_unique<CurlRangeFetcher>(curlOptions(options)))
{
    if (!m_options.subtitleFetcher)
        m_options.subtitleFetcher = [fetcherOptions = curlOptions(m_options)] { return std::make_unique<CurlFetcher>(fetcherOptions); };
}

FfmpegBackend::FfmpegBackend(Options options, std::unique_ptr<Fetcher> fetcher, std::unique_ptr<RangeFetcher> rangeFetcher)
    : m_options(std::move(options))
    , m_fetcher(std::move(fetcher))
    , m_rangeFetcher(std::move(rangeFetcher))
    , m_textureSession(kTextures, 0)
{
    m_endTrace.on = EndTrace::fromEnvironment();
    if (const char* value = getenv("PLAYER_CATCH_UP"))
        m_catchUp = atoi(value) > 0;
    if (const char* value = getenv("PLAYER_FAKE_VIDEO"))
        m_fakeVideo = atoi(value) > 0;
    if (const char* value = getenv("HLS_ALT_AUDIO"))
        m_separateOn = strcmp(value, "0") != 0;
    if (const char* value = getenv("HLS_AES128"))
        m_aesOn = strcmp(value, "0") != 0;
    if (const char* value = getenv("HLS_AUDIO_LANGUAGE"))
        m_options.audioLanguage = value;
    if (const char* value = getenv("PLAYER_GAPLESS_SHORTEST"))
        m_gaplessShortest = atof(value);
    if (const char* value = getenv("PLAYER_GAPLESS_LEAD_MS"))
        m_gaplessLead = std::clamp(atof(value) / 1000, 0.0, 5.0);
    if (const char* value = getenv("PLAYER_FILE_START_AHEAD"))
        m_fileStartAhead = std::clamp(atof(value), 0.1, kFileStartMost);
    m_aheadCap = readAheadBytes(getenv("PLAYER_READAHEAD_MB"));
    if (const char* value = getenv("PLAYER_SEEK_QUEUED"))
        m_seekQueuedOn = strcmp(value, "0") != 0;
    if (const char* value = getenv("PLAYER_RATE"))
        m_rateOn = strcmp(value, "0") != 0;
    if (const char* value = getenv("PLAYER_SEEK_RETARGET"))
        m_seekRetargetOn = strcmp(value, "0") != 0;
    if (const char* value = getenv("PLAYER_SEEK_STREAM"))
        m_seekStreamOn = strcmp(value, "0") != 0;
    if (const char* value = getenv("HLS_SEEK_RESTART"))
        m_seekStreamOn = m_seekStreamOn && strcmp(value, "1") != 0;
    if (const char* value = getenv("PLAYER_CAPTIONS"))
        m_captionsOn = atoi(value) > 0;
    if (const char* value = getenv("HLS_SUBTITLES"))
        m_subtitlesOn = strcmp(value, "0") != 0;
    m_primed = std::make_unique<PrimedFetcher>(*m_fetcher);
    HlsStream::Client& client = *this;
    Placement stream = placed("STREAM");
#ifdef __WIIU__
    wiiu_threads_report();
#endif
    m_stream = std::make_unique<HlsStream>(*m_primed, client, kMaxAhead, m_options.maxHeight, stream.core, stream.priority);
    double pixelRate = m_options.maxPixelRate;
    m_stream->setPlayable([pixelRate](const Hls::Variant& variant) {
        double frameRate = variant.frameRate > 0 ? variant.frameRate : 60;
        return pixelRate <= 0 || static_cast<double>(variant.width) * variant.height * frameRate <= pixelRate;
    });
    m_stream->setDecodable([](const Hls::Variant& variant) {
        return variant.width && variant.height ? HardwareH264::fitOver(variant.width, variant.height) : std::string();
    });
    m_stream->setSeparateAudio(m_separateOn);
    m_stream->setMaxAheadBytes(m_aheadCap);
    m_stream->setAudioLanguage(m_options.audioLanguage);
    m_stream->setAudioPlayable(audioCodecPlays);
    m_stream->setKeepAfterEnd(m_seekStreamOn);
    if (m_aesOn)
        m_stream->setDecrypt(decryptAes128);
    // The owner sets the decoder's block aside when it's first asked, so now, while the heap is
    // still in one piece.
    HardwareH264::shared();
    bool decodeUp = m_decodeThread.start(256 * 1024, [this] { decodeLoop(); }, placed("DECODE"), "VOD decode");
    bool audioUp = m_audioThread.start(256 * 1024, [this] { audioLoop(); }, placed("AUDIO"), "VOD audio");
    // Without both workers every load fails, and the one that did start stops now.
    if (!decodeUp || !audioUp) {
        {
            std::lock_guard<std::mutex> locker(m_lock);
            m_quit = true;
            m_changed.notify_all();
        }
        m_decodeThread.join();
        m_audioThread.join();
        m_workersDown = true;
        log("the %s thread didn't start, so nothing loads", decodeUp ? "audio" : "decode");
    }
    m_watch.watch("decode", m_decodeThread.native());
    m_watch.watch("audio", m_audioThread.native());
    m_watch.watch("file", m_fileThread.native());
    if (m_stream)
        m_watch.watch("stream", m_stream->thread().native());
}

FfmpegBackend::~FfmpegBackend()
{
    // Its thread asks for the position under m_lock.
    m_subtitles.reset();
    stopSource();
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_quit = true;
        m_changed.notify_all();
    }
    m_decodeThread.join();
    m_audioThread.join();
}

void FfmpegBackend::log(const char* format, ...)
{
    char line[256];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(line, sizeof(line), format, arguments);
    va_end(arguments);
    if (m_options.log)
        m_options.log(line);
    else
        OSReport("vod: %s\n", line);
}

void FfmpegBackend::logNotes(VodReader& reader)
{
    for (auto& note : reader.takeNotes()) {
        if (m_notes.insert(note).second)
            log("demux: %s", note.c_str());
    }
}

void FfmpegBackend::stopSource()
{
    m_stream->stop();
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_fileStop = true;
        m_readStop = true;
        m_changed.notify_all();
    }
    m_fileThread.join();
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_fileRunning = false;
        m_fileRetarget = false;
    }
    // With both threads stopped, their demuxing state can go. A stream sends its init again when
    // it starts over, where a file's reader stays open.
    m_chunkFirst = false;
    m_timelineStarted = false;
    m_shift = 0;
    m_separate = false;
    m_renditionFirst = false;
    m_renditionShift = 0;
    m_renditionEnd = -1;
    m_variantEnd = -1;
    m_shifts.clear();
    m_renditionReader.reset();
    m_chunkSeek = 0;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_streamSeek = 0;
    }
    if (!m_file)
        m_reader.reset();
}

bool FfmpegBackend::startSource(const std::string& url, double seconds, int variant)
{
    if (!m_file) {
        m_primed->startOver();
        return m_stream->start(url, seconds, variant);
    }
    m_fileStop = false;
    m_readStop = false;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_fileRunning = true;
        m_fileRetarget = false;
    }
    bool started = m_fileThread.start(kStackSize, [this, url, seconds] { fileLoop(url, seconds); }, placed("VOD_FILE"), "VOD file");
    if (!started) {
        std::lock_guard<std::mutex> locker(m_lock);
        m_fileRunning = false;
    }
    return started;
}

void FfmpegBackend::newSessionLocked(double startTime)
{
    ++m_session;
    m_captions.reset(startTime);
    m_startTime = startTime;
    m_offset = 0;
    m_offsetKnown = false;
    m_dropBefore = -std::numeric_limits<double>::infinity();
    m_ended = false;
    m_videoDone = false;
    m_videoUnits.clear();
    m_audioUnits.clear();
    m_hasVideo = false;
    m_hasAudio = false;
    m_firstTime = -1;
    m_bufferedFrom = -1;
    m_videoQueued = false;
    m_demuxedEnd = -1;
    m_audioEnd = -1;
    m_clockValid = false;
    m_clockRunning = false;
    for (auto& picture : m_ready)
        m_freeTextures.push_back(picture.texture);
    m_ready.clear();
    m_shownThisSession = false;
    m_catchUpArmed = false;
    m_catchingUpUntil = 0;
    m_stalledAt = -1;
    m_changed.notify_all();
}

void FfmpegBackend::resetLoadLocked()
{
    m_loadStalls = 0;
    m_stalledAt = -1;
    m_fileAudio.clear();
    m_fileAudioChosen = -1;
    m_fileAudioWanted = -1;
    m_sawVideo = false;
    m_sawAudio = false;
    m_videoDropped = false;
    m_presenting = false;
    m_seeksAsked = 0;
    m_seeksLanded = 0;
    m_framesShown = m_framesDropped = 0;
    m_seekAskedAt = -1;
    m_seekReplaced = 0;
    m_heldLogged = false;
    m_audioOpener = { };
    m_frameRate.reset();
    m_decodeCap.reset();
    m_captions = Cea608::Track();
    m_captionsLogged = false;
    m_subtitleCues.clear();
}

void FfmpegBackend::load(const std::string& url, double startTime)
{
    start(url, startTime, nullptr);
}

void FfmpegBackend::loadProbed(const std::string& url, double startTime, const Probe& probe)
{
    start(url, startTime, &probe);
}

void FfmpegBackend::start(const std::string& url, double startTime, const Probe* probe)
{
    m_subtitles.reset();
    stopSource();
    m_reader.reset();
    m_primed->clear();
    clearPushed();
    bool file = probe ? !probe->hls : !isHlsUrl(url);
    if (probe && probe->hls) {
        if (!probe->master.empty())
            m_primed->prime(url, probe->master, true, probe->masterFrom);
        if (!probe->media.empty())
            m_primed->prime(probe->mediaUrl, probe->media, probe->playlist.ended, probe->mediaFrom);
    }
    startTime = std::max(startTime, 0.0);
    if (m_options.audioOnly)
        log("sound only, video skipped unread");
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_url = url;
        m_file = file;
        ++m_load;
        m_state = State::Loading;
        m_paused = true;
        m_live = false;
        m_duration = 0;
        m_variants.clear();
        m_quality = -1;
        m_autoQuality = true;
        m_error = { };
        m_fileRequests = 0;
        resetLoadLocked();
        newSessionLocked(startTime);
        if (m_workersDown) {
            failLocked(0, url, "", "the player's threads didn't start");
            return;
        }
    }
    if (!startSource(url, startTime, -1)) {
        std::lock_guard<std::mutex> locker(m_lock);
        failLocked(0, url, "", "the stream's thread didn't start");
    }
}

SampleSink* FfmpegBackend::loadSamples(const std::string& url)
{
    m_subtitles.reset();
    stopSource();
    m_reader.reset();
    m_primed->clear();
    clearPushed();
    m_pushed = true;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_url = url;
        m_file = false;
        ++m_load;
        m_state = State::Loading;
        m_paused = true;
        m_live = false;
        m_duration = 0;
        m_variants.clear();
        m_quality = -1;
        m_autoQuality = true;
        m_error = { };
        m_fileRequests = 0;
        resetLoadLocked();
        newSessionLocked(0);
        m_offsetKnown = true;
        if (m_workersDown)
            failLocked(0, url, "", "the player's threads didn't start");
    }
    log("a load the page pushes samples for");
    return this;
}

void FfmpegBackend::unload()
{
    m_subtitles.reset();
    stopSource();
    m_reader.reset();
    m_primed->clear();
    clearPushed();
    std::lock_guard<std::mutex> locker(m_lock);
    m_url.clear();
    m_file = false;
    ++m_load;
    m_state = State::Idle;
    m_paused = true;
    m_live = false;
    m_duration = 0;
    m_variants.clear();
    m_quality = -1;
    m_autoQuality = true;
    m_error = { };
    resetLoadLocked();
    newSessionLocked(0);
}

void FfmpegBackend::setMetadataOnly(bool on)
{
    bool readOn = false;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        readOn = !on && m_metadataOnly && m_heldLogged;
        m_metadataOnly = on;
        m_changed.notify_all();
    }
    if (readOn)
        log("metadata only: reading on, for preload");
}

void FfmpegBackend::play()
{
    bool fromTheStart = false;
    const char* readOn = nullptr;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        if (m_state == State::Idle || m_state == State::Error)
            return;
        m_paused = false;
        if (m_metadataOnly && m_heldLogged)
            readOn = "play";
        m_metadataOnly = false;
        if (m_state == State::Ended && !m_live && !m_pushed)
            fromTheStart = true;
        else if (m_state == State::Ready || m_state == State::Paused)
            m_state = State::Playing;
        m_changed.notify_all();
    }
    if (readOn)
        log("metadata only: reading on, for %s", readOn);
    if (fromTheStart)
        seekFrom(0, false);
}

void FfmpegBackend::pause()
{
    std::lock_guard<std::mutex> locker(m_lock);
    m_paused = true;
    if (m_state == State::Playing)
        m_state = State::Paused;
    m_changed.notify_all();
}

void FfmpegBackend::seek(double seconds)
{
    if (m_pushed) {
        {
            std::lock_guard<std::mutex> locker(m_lock);
            ++m_seeksAsked;
            if (m_state == State::Error || m_state == State::Idle)
                m_seeksLanded = m_seeksAsked;
        }
        seekTo(seconds);
        return;
    }
    seekFrom(seconds, true);
}

// A seek the page asked for counts toward seekGeneration, and play() starting over from the end
// doesn't.
void FfmpegBackend::seekFrom(double seconds, bool counted)
{
    int variant;
    bool readOn = false;
    std::string note;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        if (m_url.empty() || m_live || m_state == State::Error || m_state == State::Idle) {
            if (counted)
                m_seeksLanded = ++m_seeksAsked;
            return;
        }
        variant = m_autoQuality ? -1 : m_quality;
        if (m_duration > 0)
            seconds = std::min(seconds, m_duration);
        seconds = std::max(seconds, 0.0);
        readOn = m_metadataOnly && m_heldLogged;
        m_metadataOnly = false;
        if (skipInQueueLocked(seconds, counted, note) || retargetLocked(seconds, counted) || seekStreamLocked(seconds, counted))
            variant = -2;
    }
    if (readOn)
        log("metadata only: reading on, for a seek");
    if (!note.empty())
        log("%s", note.c_str());
    if (variant == -2)
        return;
    restart(seconds, variant, counted);
}

bool FfmpegBackend::setQuality(int index)
{
    double position = -1;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        if (m_url.empty() || m_file || m_state == State::Error || index >= static_cast<int>(m_variants.size()))
            return false;
        m_autoQuality = index < 0;
        if (index >= 0)
            m_quality = index;
        // Handing the choice back, or picking what's playing, waits for the stream's next
        // segment. A different pick goes on from here in it, rather than play out what's queued.
        if (index >= 0 && index != m_stream->variant() && m_offsetKnown) {
            position = currentTimeLocked();
            if (seekStreamLocked(position, false, index))
                return true;
        }
    }
    if (position < 0)
        m_stream->setVariant(index);
    else
        restart(position, index);
    return true;
}

// Starts the stream or the file over at seconds, with what's queued thrown away.
void FfmpegBackend::restart(double seconds, int variant, bool counted)
{
    stopSource();
    std::string url;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        // Asked under the same lock that moves the state off Ready or Playing, so the audio loop
        // can't land it on the state from before.
        seekAskedLocked(seconds, counted);
        m_seekHow = "restarted";
        if (m_state == State::Ready)
            m_state = State::Loading;
        else if (m_state != State::Loading)
            m_state = State::Buffering;
        newSessionLocked(seconds);
        url = m_url;
    }
    if (!startSource(url, seconds, variant)) {
        std::lock_guard<std::mutex> locker(m_lock);
        failLocked(0, url, "", "the stream's thread didn't start");
    }
}

void FfmpegBackend::seekAskedLocked(double seconds, bool counted)
{
    if (!counted)
        return;
    ++m_seeksAsked;
    if (m_seekAskedAt >= 0)
        ++m_seekReplaced;
    m_seekAskedAt = now();
    m_seekTarget = seconds;
}

// A seek ahead to what's demuxed: the units before the keyframe at or before the time go, and the
// source reads on from where it is. The decoder and the audio start over as for any seek.
bool FfmpegBackend::skipInQueueLocked(double seconds, bool counted, std::string& note)
{
    if (!m_seekQueuedOn || m_live || m_pushed || !m_offsetKnown || m_videoDone)
        return false;
    if (m_state != State::Ready && m_state != State::Playing && m_state != State::Paused && m_state != State::Buffering)
        return false;
    double target = seconds - m_offset;
    bool video = m_hasVideo && !m_options.audioOnly;
    if (!video && !m_hasAudio)
        return false;
    auto keyframe = m_videoUnits.end();
    if (video) {
        if (m_videoUnits.empty() || m_videoUnits.back().time + m_videoUnits.back().duration <= target)
            return false;
        for (auto unit = m_videoUnits.begin(); unit != m_videoUnits.end() && unit->time <= target; ++unit) {
            if (unit->keyframe)
                keyframe = unit;
        }
        if (keyframe == m_videoUnits.end())
            return false;
    }
    if (m_hasAudio && (m_audioUnits.empty() || m_audioUnits.front().time > target || m_audioEnd <= target))
        return false;
    if (m_hasAudio && !m_audioUnits.front().opensDecoder && !m_audioOpener.set)
        return false;

    std::deque<VodReader::Unit> videoUnits(std::make_move_iterator(keyframe), std::make_move_iterator(m_videoUnits.end()));
    std::deque<VodReader::Unit> audioUnits = std::move(m_audioUnits);
    AudioOpener opener = m_audioOpener;
    while (audioUnits.size() > 1 && audioUnits.front().time + audioUnits.front().duration <= target) {
        auto& unit = audioUnits.front();
        if (unit.opensDecoder)
            opener = { true, unit.codec, std::move(unit.config), unit.sampleRate, unit.channels };
        audioUnits.pop_front();
    }
    // The audio decoder starts over too, so the first unit kept opens it the way it's open now.
    if (!audioUnits.empty() && !audioUnits.front().opensDecoder && opener.set) {
        auto& unit = audioUnits.front();
        unit.opensDecoder = true;
        unit.codec = opener.codec;
        unit.config = opener.config;
        unit.sampleRate = opener.sampleRate;
        unit.channels = opener.channels;
    }
    double offset = m_offset;
    double bufferedFrom = m_bufferedFrom;
    double demuxedEnd = m_demuxedEnd;
    double audioEnd = m_audioEnd;
    bool ended = m_ended;
    bool hasVideo = m_hasVideo;
    bool hasAudio = m_hasAudio;
    unsigned session = m_session;
    double from = currentTimeLocked();
    size_t dropped = static_cast<size_t>(keyframe - m_videoUnits.begin());
    seekAskedLocked(seconds, counted);
    m_seekHow = "from what's queued";
    if (m_state == State::Ready)
        m_state = State::Loading;
    else
        m_state = State::Buffering;
    newSessionLocked(seconds);
    m_offset = offset;
    m_offsetKnown = true;
    m_bufferedFrom = bufferedFrom;
    m_demuxedEnd = demuxedEnd;
    m_audioEnd = audioEnd;
    m_ended = ended;
    m_hasVideo = hasVideo;
    m_hasAudio = hasAudio;
    m_videoQueued = !videoUnits.empty();
    m_videoUnits = std::move(videoUnits);
    m_audioUnits = std::move(audioUnits);
    m_firstTime = std::numeric_limits<double>::infinity();
    if (!m_videoUnits.empty())
        m_firstTime = m_videoUnits.front().time;
    if (!m_audioUnits.empty())
        m_firstTime = std::min(m_firstTime, m_audioUnits.front().time);
    if (m_readSession == session)
        m_readSession = m_session;
    m_changed.notify_all();
    char line[160];
    snprintf(line, sizeof(line), "seek from %.1f s to %.1f s within what's queued: %zu video units dropped, %.1f s ahead kept, the source reads on",
        from, seconds, dropped, demuxedEnd - target);
    note = line;
    return true;
}

// A file whose thread is still up moves to the newest time on that thread. The read it's waiting
// on stops, unless it's still opening the file, which the new time needs as much as the old.
bool FfmpegBackend::retargetLocked(double seconds, bool counted)
{
    if (!m_seekRetargetOn || !m_file || !m_fileRunning || m_fileStop)
        return false;
    double offset = m_offset;
    bool offsetKnown = m_offsetKnown;
    bool hasVideo = m_hasVideo;
    bool hasAudio = m_hasAudio;
    bool pending = m_fileRetarget;
    seekAskedLocked(seconds, counted);
    m_seekHow = pending ? "the file moved on its thread, over a move not yet made" : "the file moved on its thread";
    if (m_state == State::Ready)
        m_state = State::Loading;
    else if (m_state != State::Loading)
        m_state = State::Buffering;
    newSessionLocked(seconds);
    // A file is timed from its first unit, which this doesn't change.
    m_offset = offset;
    m_offsetKnown = offsetKnown;
    m_hasVideo = hasVideo;
    m_hasAudio = hasAudio;
    m_fileRetarget = true;
    if (!m_opening)
        m_readStop = true;
    m_changed.notify_all();
    return true;
}

// A playlist that has ended moves to the segment holding the time on the stream's own thread, with
// the playlists it has. The stream's reader and timeline start over at its first chunk after it,
// the way they do after a restart.
bool FfmpegBackend::seekStreamLocked(double seconds, bool counted, int variant, bool audioAgain)
{
    if (!m_seekStreamOn || m_file || m_live || m_pushed || m_state == State::Error || m_state == State::Idle)
        return false;
    // A quality of the page's own that isn't playing yet comes along.
    if (variant == HlsStream::kKeepVariant && !m_autoQuality && m_quality != m_stream->variant())
        variant = m_quality;
    unsigned number = m_stream->seek(seconds, variant, audioAgain);
    if (!number)
        return false;
    bool hasVideo = m_hasVideo;
    bool hasAudio = m_hasAudio;
    seekAskedLocked(seconds, counted);
    m_seekHow = "the stream moved on its thread";
    if (m_state == State::Ready)
        m_state = State::Loading;
    else if (m_state != State::Loading)
        m_state = State::Buffering;
    newSessionLocked(seconds);
    m_hasVideo = hasVideo;
    m_hasAudio = hasAudio;
    m_streamSeek = number;
    m_changed.notify_all();
    return true;
}

bool FfmpegBackend::takeRetargetLocked(double& seconds)
{
    if (!m_fileRetarget)
        return false;
    m_fileRetarget = false;
    m_readStop = false;
    seconds = m_startTime;
    m_readSession = m_session;
    return true;
}

bool FfmpegBackend::heldLocked() const
{
    return m_metadataOnly && m_firstTime >= 0 && (m_videoQueued || !m_hasVideo || m_options.audioOnly);
}

void FfmpegBackend::setVolume(double volume)
{
    std::lock_guard<std::mutex> locker(m_lock);
    m_volume = std::clamp(volume, 0.0, 1.0);
    m_changed.notify_all();
}

void FfmpegBackend::setMuted(bool muted)
{
    std::lock_guard<std::mutex> locker(m_lock);
    m_muted = muted;
    m_changed.notify_all();
}

void FfmpegBackend::setRate(double rate)
{
    std::string line;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_askedRate = rate;
        updateRateLocked(line);
        m_changed.notify_all();
    }
    if (!line.empty())
        log("%s", line.c_str());
}

double FfmpegBackend::maxRateLocked() const
{
    if (!m_rateOn || m_live)
        return 0;
    if (!m_sawVideo || m_videoDropped || m_options.audioOnly)
        return kFastestRate;
    return std::min(pixelCap(m_pictureWidth, m_pictureHeight, m_frameRate.fps(), m_options.maxPixelRate), m_decodeCap.cap());
}

void FfmpegBackend::updateRateLocked(std::string& line)
{
    double cap = maxRateLocked();
    char text[200];
    // At rate 1 the cap only changes what the page reads as the most, so it goes unlogged.
    if (cap != m_loggedCap && m_askedRate != 1) {
        m_loggedCap = cap;
        if (!m_rateOn)
            snprintf(text, sizeof(text), "rate: every rate plays at 1x, PLAYER_RATE=0");
        else if (m_live)
            snprintf(text, sizeof(text), "rate: every rate plays at 1x, live");
        else if (!m_sawVideo && !m_sawAudio)
            snprintf(text, sizeof(text), "rate: the most is %.2fx, nothing loaded yet", cap);
        else if (!m_sawVideo || m_videoDropped || m_options.audioOnly)
            snprintf(text, sizeof(text), "rate: the most is %.2fx, sound alone", cap);
        else if (m_decodeCap.cap() < kFastestRate)
            snprintf(text, sizeof(text), "rate: the most is %.2fx, %ux%u at %.0f fps, the decoder put out %.0f%% of the pictures needed",
                cap, m_pictureWidth, m_pictureHeight, m_frameRate.fps(), m_decodeCap.share() * 100);
        else
            snprintf(text, sizeof(text), "rate: the most is %.2fx, %ux%u at %.0f fps", cap, m_pictureWidth, m_pictureHeight,
                m_frameRate.fps());
        line = text;
    }
    double play = rateToPlay(m_askedRate, cap);
    if (play != m_playRate || m_askedRate != m_loggedRate) {
        m_playRate = play;
        m_loggedRate = m_askedRate;
        snprintf(text, sizeof(text), "rate: plays at %.2fx, the page asked for %.2fx, the most is %.2fx", play, m_askedRate, cap);
        line += line.empty() ? "" : "; ";
        line += text;
    }
}

void FfmpegBackend::setAudioTap(std::shared_ptr<AudioTap> tap)
{
    std::lock_guard<std::mutex> locker(m_lock);
    m_tap = std::move(tap);
    m_changed.notify_all();
}

Biscotti::Player::Status FfmpegBackend::status()
{
    runReadyCallbacks();
    std::lock_guard<std::mutex> locker(m_lock);
    return statusLocked();
}

Media::Status FfmpegBackend::mediaStatus()
{
    runReadyCallbacks();
    std::lock_guard<std::mutex> locker(m_lock);
    Media::Status status;
    static_cast<Biscotti::Player::Status&>(status) = statusLocked();
    status.live = m_live;
    if (!m_live && m_duration > 0)
        status.seekable.push_back({ 0, m_duration });
    status.hasVideo = m_sawVideo;
    status.hasAudio = m_sawAudio;
    status.presenting = m_presenting;
    status.seekGeneration = m_seeksLanded;
    status.rate = m_playRate;
    status.maxRate = maxRateLocked();
    status.framesShown = m_framesShown;
    status.framesDropped = m_framesDropped;
    return status;
}

unsigned FfmpegBackend::fileRequests()
{
    return m_fileRequests;
}

HlsStream::AudioTracks FfmpegBackend::audioTracks()
{
    {
        std::lock_guard<std::mutex> locker(m_lock);
        if (m_file) {
            HlsStream::AudioTracks tracks;
            tracks.renditions = m_fileAudio;
            tracks.chosen = m_fileAudioWanted >= 0 ? m_fileAudioWanted : m_fileAudioChosen;
            return tracks;
        }
    }
    return m_stream->audioTracks();
}

std::vector<Hls::Rendition> FfmpegBackend::renditions()
{
    return m_stream->renditions();
}

namespace {

// The SUBTITLES renditions with their own playlist, of the first group a variant names, or of any
// group when no variant names one.
std::vector<Hls::Rendition> subtitleRenditions(const std::vector<Hls::Rendition>& renditions, const std::vector<Hls::Variant>& variants)
{
    std::string group;
    for (auto& variant : variants) {
        if (!variant.subtitlesGroup.empty()) {
            group = variant.subtitlesGroup;
            break;
        }
    }
    std::vector<Hls::Rendition> out;
    for (auto& rendition : renditions) {
        if (rendition.type != Hls::Rendition::Type::Subtitles || rendition.uri.empty())
            continue;
        if (!group.empty() && rendition.group != group)
            continue;
        if (group.empty() && !out.empty() && rendition.group != out.front().group)
            continue;
        out.push_back(rendition);
    }
    return out;
}

} // namespace

std::vector<TextTrack> FfmpegBackend::textTracks()
{
    std::vector<TextTrack> out;
    std::vector<Hls::Variant> variants;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        if (m_captionsOn && m_captions.seen()) {
            TextTrack track;
            track.format = TextTrack::Format::Text;
            track.captions = true;
            track.label = "CC1";
            out.push_back(track);
        }
        variants = m_variants;
        if (m_file || m_pushed || !m_subtitlesOn)
            return out;
    }
    auto subtitles = subtitleRenditions(m_stream->renditions(), variants);
    for (size_t index = 0; index < subtitles.size(); ++index) {
        TextTrack track;
        track.id = static_cast<int>(index) + 1;
        track.label = subtitles[index].name;
        track.language = subtitles[index].language;
        track.isDefault = subtitles[index].isDefault;
        track.forced = subtitles[index].forced;
        out.push_back(track);
    }
    // A pick that came before the master did starts once its rendition is known.
    if (m_textTrack >= 1 && !m_subtitles && static_cast<size_t>(m_textTrack) <= subtitles.size())
        followSubtitles(subtitles[static_cast<size_t>(m_textTrack) - 1].uri);
    return out;
}

std::vector<TextCue> FfmpegBackend::takeTextCues()
{
    std::lock_guard<std::mutex> locker(m_lock);
    auto cues = m_captions.takeCues();
    cues.insert(cues.end(), std::make_move_iterator(m_subtitleCues.begin()), std::make_move_iterator(m_subtitleCues.end()));
    m_subtitleCues.clear();
    return cues;
}

void FfmpegBackend::showTextTrack(int id)
{
    if (id == m_textTrack)
        return;
    m_textTrack = id;
    m_subtitles.reset();
    // textTracks() starts the new one, where the renditions are known.
    textTracks();
}

void FfmpegBackend::followSubtitles(const std::string& url)
{
    if (!m_options.subtitleFetcher)
        return;
    auto fetcher = m_options.subtitleFetcher();
    if (!fetcher)
        return;
    unsigned load;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        load = m_load;
    }
    auto locate = [this] {
        std::lock_guard<std::mutex> locker(m_lock);
        HlsSubtitles::Where where;
        where.known = m_offsetKnown && m_state != State::Error;
        where.position = currentTimeLocked();
        where.mediaToPlayer = m_shift + m_offset;
        where.live = m_live;
        return where;
    };
    auto deliver = [this, load](std::vector<TextCue>&& cues) {
        std::lock_guard<std::mutex> locker(m_lock);
        if (m_load != load)
            return;
        m_subtitleCues.insert(m_subtitleCues.end(), std::make_move_iterator(cues.begin()), std::make_move_iterator(cues.end()));
        // Nobody taking them leaves the oldest to go.
        constexpr size_t kKept = 4096;
        if (m_subtitleCues.size() > kKept)
            m_subtitleCues.erase(m_subtitleCues.begin(), m_subtitleCues.begin() + static_cast<ptrdiff_t>(m_subtitleCues.size() - kKept));
    };
    log("subtitles: following track %d", m_textTrack);
    m_subtitles = std::make_unique<HlsSubtitles>(std::move(fetcher), m_textTrack, url, std::move(locate), std::move(deliver),
        [this](const std::string& line) { log("%s", line.c_str()); });
}

void FfmpegBackend::setAudioTrack(int index)
{
    double position = -1;
    int variant = -1;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        if (m_url.empty() || m_state == State::Error)
            return;
        position = m_offsetKnown ? currentTimeLocked() : m_startTime;
        variant = m_autoQuality ? -1 : m_quality;
        // A file's track goes to its reader on the file's thread, which the restart starts over.
        if (m_file) {
            int current = m_fileAudioWanted >= 0 ? m_fileAudioWanted : m_fileAudioChosen;
            if (index < 0 || index >= static_cast<int>(m_fileAudio.size()) || index == current)
                return;
            m_fileAudioWanted = index;
        }
    }
    if (!m_file) {
        m_stream->setAudioRendition(index);
        std::lock_guard<std::mutex> locker(m_lock);
        if (position >= 0 && seekStreamLocked(position, false, HlsStream::kKeepVariant, true))
            return;
    }
    if (position >= 0)
        restart(position, variant);
}

std::vector<TrackInfo> FfmpegBackend::tracks()
{
    auto audio = audioTracks();
    std::vector<TrackInfo> out;
    if (audio.renditions.size() < 2)
        return out;
    for (size_t index = 0; index < audio.renditions.size(); ++index) {
        auto& rendition = audio.renditions[index];
        out.push_back({ TrackType::Audio, static_cast<int>(index), rendition.name, rendition.language, static_cast<int>(index) == audio.chosen });
    }
    return out;
}

void FfmpegBackend::selectTrack(TrackType kind, int id)
{
    if (kind == TrackType::Audio)
        setAudioTrack(id);
}

FfmpegBackend::Counts FfmpegBackend::takeCounts()
{
    std::lock_guard<std::mutex> locker(m_lock);
    Counts counts = m_counts;
    counts.clockRunning = m_clockRunning;
    m_counts = Counts();
    return counts;
}

Biscotti::Player::Status FfmpegBackend::statusLocked() const
{
    Status status;
    status.state = m_state;
    status.paused = m_paused;
    status.currentTime = currentTimeLocked();
    status.duration = m_live ? std::numeric_limits<double>::infinity() : m_duration;
    if (m_captionsOn)
        status.caption.text = m_captions.at(status.currentTime, status.caption.changes, &status.caption.startTime);
    // From where the source started reading, behind the playhead too, to what's demuxed.
    if (m_offsetKnown && m_demuxedEnd >= 0) {
        double end = m_demuxedEnd + m_offset;
        if (!m_live && m_duration > 0)
            end = std::min(end, m_duration);
        double from = m_bufferedFrom >= 0 ? std::max(m_bufferedFrom + m_offset, 0.0) : status.currentTime;
        from = std::min(from, status.currentTime);
        if (end > from && end > status.currentTime)
            status.buffered.push_back({ from, end });
    }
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
    return status;
}

void FfmpegBackend::variants(const std::vector<Hls::Variant>& variants)
{
    std::lock_guard<std::mutex> locker(m_lock);
    m_variants = variants;
    if (m_autoQuality && !variants.empty())
        m_quality = m_stream->variant();
}

void FfmpegBackend::playlist(bool live, double duration)
{
    std::lock_guard<std::mutex> locker(m_lock);
    m_live = live;
    m_duration = duration;
}

// On the stream's thread.
bool FfmpegBackend::chunk(const HlsStream::Chunk& chunk)
{
    bool moved = false;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        // From before a seek the stream hasn't taken yet.
        if (chunk.seek != m_streamSeek)
            return !m_quit && m_state != State::Error;
        if (chunk.seek != m_chunkSeek) {
            moved = true;
            m_chunkSeek = chunk.seek;
            m_chunkFirst = false;
            m_timelineStarted = false;
            m_shift = 0;
            m_renditionFirst = false;
            m_renditionShift = 0;
            m_renditionEnd = -1;
            m_variantEnd = -1;
            m_shifts.clear();
        }
    }
    // The init goes out again ahead of the first segment after a seek, so each reader starts over.
    if (moved) {
        m_reader.reset();
        m_renditionReader.reset();
    }
    if (chunk.altAudio) {
        if (!m_renditionReader)
            m_renditionReader = std::make_unique<VodReader>([this](VodReader::Unit&& unit) { takeRenditionUnit(std::move(unit)); }, true);
        m_renditionStart = chunk.start;
        m_renditionFirst = !chunk.init;
        m_renditionSequence = chunk.discontinuitySequence;
        bool read = m_renditionReader->segment(chunk.data, chunk.size, chunk.init, chunk.discontinuity);
        bool audio = m_renditionReader->hasAudio();
        logNotes(*m_renditionReader);
        std::lock_guard<std::mutex> locker(m_lock);
        if (!read) {
            failLocked(0, m_url, "", "the audio rendition didn't read: " + m_renditionReader->error());
            return false;
        }
        m_hasAudio = m_hasAudio || audio;
        m_sawAudio = m_sawAudio || audio;
        m_changed.notify_all();
        return !m_quit && m_state != State::Error;
    }
    if (!m_reader)
        m_reader = std::make_unique<VodReader>([this](VodReader::Unit&& unit) { takeUnit(std::move(unit)); }, m_options.audioOnly);
    m_chunkStart = chunk.start;
    m_chunkFirst = !chunk.init;
    m_chunkSequence = chunk.discontinuitySequence;
    bool read = m_reader->segment(chunk.data, chunk.size, chunk.init, chunk.discontinuity);
    bool video = m_reader->hasVideo();
    logNotes(*m_reader);
    // The variant's own audio doesn't count while a rendition's plays.
    bool audio = m_reader->hasAudio() && !m_separate;

    std::lock_guard<std::mutex> locker(m_lock);
    if (!read) {
        failLocked(0, m_url, "", "the stream didn't read: " + m_reader->error());
        return false;
    }
    m_hasVideo = !m_videoDropped && (m_hasVideo || video);
    m_hasAudio = m_hasAudio || audio;
    m_sawVideo = !m_videoDropped && (m_sawVideo || video);
    m_sawAudio = m_sawAudio || audio;
    if (!chunk.init && m_autoQuality)
        m_quality = chunk.variant;
    m_changed.notify_all();
    return !m_quit && m_state != State::Error;
}

// On the stream's thread, before the chunks it's about.
void FfmpegBackend::audioChanged(const HlsStream::AudioTracks& tracks)
{
    m_separate = tracks.separate;
    if (!tracks.reason.empty())
        log("hls audio: %s%s", tracks.reason.c_str(), m_separateOn ? "" : " (HLS_ALT_AUDIO=0)");
}

// On the stream's thread.
void FfmpegBackend::picked(const Hls::Variant& variant, double throughput)
{
    log("switching to %s, %.1f Mbit/s, for segments coming at %.1f Mbit/s", variant.name.c_str(), variant.bandwidth / 1e6,
        throughput / 1e6);
}

// On the stream's thread.
void FfmpegBackend::seeked(double startTime, uint64_t sequence, double segmentStart, bool cut, const Hls::Variant* variant,
    bool fetched)
{
    const char* stopped = cut ? ", a fetch stopped partway" : "";
    if (variant)
        log("seek to %.1f s: the stream goes on in %s from segment %llu at %.1f s, %s%s", startTime, variant->name.c_str(),
            static_cast<unsigned long long>(sequence), segmentStart, fetched ? "its playlist fetched" : "with the playlist it has",
            stopped);
    else
        log("seek to %.1f s: the stream goes on from segment %llu at %.1f s %s%s", startTime,
            static_cast<unsigned long long>(sequence), segmentStart,
            fetched ? "with its playlist fetched again" : "with the playlists it has", stopped);
}

// On the stream's thread.
void FfmpegBackend::retrying(HlsStream::Fetch what, int failed, double wait, double ahead, bool linkBack)
{
    log("retry: %s", retryNote(HlsStream::name(what), failed, wait, ahead, linkBack).c_str());
}

double FfmpegBackend::ahead()
{
    bool first = false;
    double ahead = 0;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        if (m_demuxedEnd < 0)
            return 0;
        if (heldLocked()) {
            first = !m_heldLogged;
            m_heldLogged = true;
            ahead = std::numeric_limits<double>::infinity();
        } else
            ahead = m_demuxedEnd - clockLocked();
    }
    if (first)
        log("metadata only: holding the stream after its first units");
    return ahead;
}

uint64_t FfmpegBackend::aheadBytes()
{
    std::string note;
    uint64_t held = 0;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        held = heldBytesLocked();
        if (m_demuxedEnd >= 0)
            aheadCappedLocked(m_demuxedEnd - clockLocked(), note);
    }
    logReadAhead(note);
    return held;
}

uint64_t FfmpegBackend::heldBytesLocked() const
{
    return heldBytes(m_videoUnits) + heldBytes(m_audioUnits) + heldBytes(m_backlog);
}

bool FfmpegBackend::aheadCappedLocked(double ahead, std::string& note)
{
    bool waiting = m_state == State::Loading || m_state == State::Buffering;
    double restart = m_file ? std::min(m_fileStartAhead * (1 + m_loadStalls), kFileStartMost) : kStartAhead;
    if (!m_aheadCap || ahead < readAheadFloor(HlsStream::kBytesFloor, waiting, restart))
        return false;
    uint64_t held = heldBytesLocked();
    if (held < m_aheadCap)
        return false;
    double time = now();
    if (m_aheadCapLogged < 0 || time - m_aheadCapLogged >= kReadAheadLogGap) {
        m_aheadCapLogged = time;
        char line[96];
        snprintf(line, sizeof(line), "media: read-ahead held %.1f MB of %u, %.1f s ahead", megabytes(static_cast<int64_t>(held)),
            static_cast<unsigned>(m_aheadCap / (1024 * 1024)), ahead);
        note = line;
    }
    return true;
}

void FfmpegBackend::logReadAhead(const std::string& note)
{
    if (!note.empty())
        log("%s", note.c_str());
}

void FfmpegBackend::failed(int status, const std::string& url, const std::string& body, const std::string& message)
{
    std::lock_guard<std::mutex> locker(m_lock);
    failLocked(status, url, body, message);
}

void FfmpegBackend::ended()
{
    std::lock_guard<std::mutex> locker(m_lock);
    // A seek the stream hasn't taken yet came after its last segment.
    if (!m_file && m_chunkSeek != m_streamSeek)
        return;
    m_ended = true;
    m_changed.notify_all();
}

// The first failure is the one the page hears about.
void FfmpegBackend::failLocked(int status, const std::string& url, const std::string& body, const std::string& message)
{
    if (m_state == State::Error || m_state == State::Idle)
        return;
    m_error = { status, url, body, message };
    m_state = State::Error;
    m_seeksLanded = m_seeksAsked;
    m_changed.notify_all();
}

// On the stream's or the file's thread, from the reader.
void FfmpegBackend::takeUnit(VodReader::Unit&& unit)
{
    double time = unit.time;
    std::lock_guard<std::mutex> locker(m_lock);
    // From a read a seek stopped, for the session before it.
    if (m_file && m_readSession != m_session)
        return;
    // From a stream's chunk a seek came in the middle of.
    if (!m_file && m_chunkSeek != m_streamSeek)
        return;
    if (m_separate && !unit.video)
        return;
    if (m_chunkFirst) {
        m_chunkFirst = false;
        // With a rendition's audio beside it, the variant goes on from its own end.
        double end = m_separate ? m_variantEnd : m_demuxedEnd;
        if (!m_timelineStarted) {
            m_timelineStarted = true;
            // A playlist's session is timed from where its first segment starts, a live one's
            // from where it joined.
            m_offset = (m_live ? m_startTime : m_chunkStart) - time;
            m_offsetKnown = true;
        } else if (m_separate && m_variantEnd < 0) {
            // The rendition's audio came first: the same stretch gets the same shift.
            auto known = m_shifts.find(m_chunkSequence);
            if (known != m_shifts.end())
                m_shift = known->second;
        } else if (std::fabs(time + m_shift - end) > kJump)
            m_shift = end - time;
        if (m_separate)
            m_shifts[m_chunkSequence] = m_shift;
    }
    unit.time = time + m_shift;
    if (m_separate)
        m_variantEnd = std::max(m_variantEnd, unit.time + unit.duration);
    queueUnitLocked(std::move(unit));
}

// On the stream's thread, from the rendition's reader.
void FfmpegBackend::takeRenditionUnit(VodReader::Unit&& unit)
{
    double time = unit.time;
    std::lock_guard<std::mutex> locker(m_lock);
    if (unit.video || m_chunkSeek != m_streamSeek)
        return;
    if (m_renditionFirst) {
        m_renditionFirst = false;
        auto known = m_shifts.find(m_renditionSequence);
        if (!m_timelineStarted) {
            m_timelineStarted = true;
            m_offset = (m_live ? m_startTime : m_renditionStart) - time;
            m_offsetKnown = true;
            m_renditionShift = 0;
            m_shifts[m_renditionSequence] = 0;
        } else if (known != m_shifts.end())
            m_renditionShift = known->second;
        else if (m_renditionEnd < 0)
            m_renditionShift = m_shift;
        else if (std::fabs(time + m_renditionShift - m_renditionEnd) > kJump)
            m_renditionShift = m_renditionEnd - time;
    }
    unit.time = time + m_renditionShift;
    m_renditionEnd = std::max(m_renditionEnd, unit.time + unit.duration);
    queueUnitLocked(std::move(unit));
}

void FfmpegBackend::queueUnitLocked(VodReader::Unit&& unit)
{
    double time = unit.time;
    if (m_firstTime < 0)
        m_firstTime = time;
    m_bufferedFrom = m_bufferedFrom < 0 ? time : std::min(m_bufferedFrom, time);
    m_demuxedEnd = std::max(m_demuxedEnd, time + unit.duration);
    if (unit.video && m_videoDropped)
        return;
    if (unit.video) {
        m_videoQueued = true;
        m_frameRate.unit(time);
        if (m_captionsOn && !m_pushed && unit.videoCodec == VideoCodec::H264) {
            m_captions.accessUnit(unit.data.data(), unit.data.size(), time + m_offset);
            if (!m_captionsLogged && m_captions.seen()) {
                m_captionsLogged = true;
                log("captions: 608 CC1 in the video, first near %.1f s", time + m_offset);
            }
        }
        m_videoUnits.push_back(std::move(unit));
        return;
    }
    m_audioEnd = std::max(m_audioEnd, time + unit.duration);
    m_audioUnits.push_back(std::move(unit));
}

FfmpegBackend::PushedTrack* FfmpegBackend::pushedTrack(uint32_t trackId)
{
    auto found = std::find_if(
        m_pushedTracks.begin(), m_pushedTracks.end(), [trackId](const PushedTrack& pushed) { return pushed.track.id == trackId; });
    return found != m_pushedTracks.end() ? &*found : nullptr;
}

// The pushed source ends with any load or unload, and callbacks for it never run.
void FfmpegBackend::clearPushed()
{
    m_pushed = false;
    m_pushedTracks.clear();
    m_pushedConfigs.clear();
    m_readyCallbacks.clear();
}

void FfmpegBackend::pushedKindsLocked()
{
    m_hasVideo = !m_options.audioOnly && !m_videoDropped && std::any_of(m_pushedTracks.begin(), m_pushedTracks.end(),
        [](const PushedTrack& pushed) { return pushed.track.kind == TrackKind::Video; });
    m_hasAudio = std::any_of(m_pushedTracks.begin(), m_pushedTracks.end(),
        [](const PushedTrack& pushed) { return pushed.track.kind == TrackKind::Audio; });
    m_sawVideo = m_sawVideo || m_hasVideo;
    m_sawAudio = m_sawAudio || m_hasAudio;
}

void FfmpegBackend::configure(const Track& track)
{
    if (!m_pushed || track.kind == TrackKind::Other)
        return;
    m_pushedTracks.erase(std::remove_if(m_pushedTracks.begin(), m_pushedTracks.end(),
                             [&](const PushedTrack& pushed) { return pushed.track.kind == track.kind && pushed.track.id != track.id; }),
        m_pushedTracks.end());
    if (PushedTrack* pushed = pushedTrack(track.id))
        pushed->track = track;
    else
        m_pushedTracks.push_back({ track, -1, false });
    {
        std::lock_guard<std::mutex> locker(m_lock);
        pushedKindsLocked();
        m_changed.notify_all();
    }
    if (track.kind == TrackKind::Video)
        log("pushed track %u: video, %ux%u", track.id, track.width, track.height);
    else
        log("pushed track %u: audio, %u Hz, %u channels", track.id, track.sampleRate, track.channels);
}

void FfmpegBackend::enqueue(uint32_t trackId, const Sample& sample, uint32_t timescale)
{
    PushedTrack* pushed = m_pushed ? pushedTrack(trackId) : nullptr;
    // Audio only, a video track's samples go nowhere and it always takes more.
    if (!pushed || (m_options.audioOnly && pushed->track.kind == TrackKind::Video))
        return;
    VodReader::Unit unit;
    Sample copy = sample;
    if (!VodReader::makeUnit(pushed->track, timescale ? timescale : pushed->track.timescale, std::move(copy), m_pushedConfigs, unit))
        return;
    pushed->end = std::max(pushed->end, unit.time + unit.duration);
    pushed->ended = false;
    std::lock_guard<std::mutex> locker(m_lock);
    if (m_state == State::Error)
        return;
    // More after the end: the page took its end of stream back.
    m_ended = false;
    m_videoDone = false;
    queueUnitLocked(std::move(unit));
    m_changed.notify_all();
}

void FfmpegBackend::flush(uint32_t trackId)
{
    PushedTrack* pushed = m_pushed ? pushedTrack(trackId) : nullptr;
    if (!pushed)
        return;
    // The track's samples come again, and its end after them.
    pushed->end = -1;
    pushed->ended = false;
    std::lock_guard<std::mutex> locker(m_lock);
    m_ended = false;
    m_videoDone = false;
    // What's left ends where playing is, or where what's already decoded ends.
    double clock = m_clockValid ? clockLocked() : m_startTime - m_offset;
    if (pushed->track.kind == TrackKind::Video) {
        m_videoUnits.clear();
        ++m_videoFlushes;
        m_demuxedEnd = std::min(m_demuxedEnd, std::max(clock, m_audioEnd));
    } else {
        m_audioUnits.clear();
        m_audioEnd = std::min(m_audioEnd, clock);
    }
    m_changed.notify_all();
}

bool FfmpegBackend::readyForMore(uint32_t trackId)
{
    std::lock_guard<std::mutex> locker(m_lock);
    return readyLocked(trackId);
}

bool FfmpegBackend::readyLocked(uint32_t trackId)
{
    if (!m_pushed || m_state == State::Error)
        return false;
    // A track not configured yet takes its first sample, since WebCore asks before it hands one
    // over and the configure comes with that sample.
    PushedTrack* pushed = pushedTrack(trackId);
    if (!pushed)
        return true;
    double clock = m_clockValid ? clockLocked() : m_startTime - m_offset;
    if (pushed->end >= 0 && pushed->end - clock >= m_options.pushAhead)
        return false;
    size_t bytes = 0;
    for (auto& unit : pushed->track.kind == TrackKind::Video ? m_videoUnits : m_audioUnits)
        bytes += unit.data.size();
    return bytes < m_options.pushBytes;
}

void FfmpegBackend::whenReadyForMore(uint32_t trackId, std::function<void()> callback)
{
    if (m_pushed && callback)
        m_readyCallbacks.emplace_back(trackId, std::move(callback));
}

// On the View's thread, with the lock free, since a callback pushes more.
void FfmpegBackend::runReadyCallbacks()
{
    if (m_readyCallbacks.empty())
        return;
    std::vector<std::function<void()>> due;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        for (auto waiting = m_readyCallbacks.begin(); waiting != m_readyCallbacks.end();) {
            if (readyLocked(waiting->first)) {
                due.push_back(std::move(waiting->second));
                waiting = m_readyCallbacks.erase(waiting);
            } else
                ++waiting;
        }
    }
    for (auto& callback : due)
        callback();
}

void FfmpegBackend::endOfTrack(uint32_t trackId)
{
    PushedTrack* pushed = m_pushed ? pushedTrack(trackId) : nullptr;
    if (!pushed || pushed->ended)
        return;
    pushed->ended = true;
    if (!std::all_of(m_pushedTracks.begin(), m_pushedTracks.end(), [](const PushedTrack& track) { return track.ended; }))
        return;
    double end;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_ended = true;
        end = m_demuxedEnd + m_offset;
        m_changed.notify_all();
    }
    log("the pushed media ends at %.3f s", end);
}

void FfmpegBackend::seekTo(double seconds)
{
    if (!m_pushed)
        return;
    for (auto& pushed : m_pushedTracks) {
        pushed.end = -1;
        pushed.ended = false;
    }
    // A new session's audio decoder starts over and needs the config again.
    m_pushedConfigs.clear();
    {
        std::lock_guard<std::mutex> locker(m_lock);
        if (m_state == State::Error || m_state == State::Idle)
            return;
        if (m_duration > 0)
            seconds = std::min(seconds, m_duration);
        seconds = std::max(seconds, 0.0);
        if (m_state == State::Ready)
            m_state = State::Loading;
        else if (m_state != State::Loading)
            m_state = State::Buffering;
        newSessionLocked(seconds);
        m_offsetKnown = true;
        pushedKindsLocked();
    }
    log("pushed seek to %.3f s", seconds);
}

void FfmpegBackend::setDuration(double seconds)
{
    std::lock_guard<std::mutex> locker(m_lock);
    if (m_pushed)
        m_duration = std::isfinite(seconds) && seconds > 0 ? seconds : 0;
}

// On the file's thread: opens the file the first time, moves to seconds, then reads while less
// than kMaxAhead is waiting, moving again for each seek retargetLocked() hands it.
void FfmpegBackend::fileLoop(std::string url, double seconds)
{
    bool opened = false;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_readSession = m_session;
    }
    if (!m_reader || !m_reader->fileOpen()) {
        log("opening %s", urlForLog(url).c_str());
        RangeFetcher::Counts before = m_rangeFetcher->counts();
        double began = now();
        {
            std::lock_guard<std::mutex> locker(m_lock);
            m_opening = true;
            m_openStart = began;
            m_openCounts = before;
            m_openBytes = 0;
            m_openProgressAt = began;
            m_openLoggedAt = began;
        }
        m_reader = std::make_unique<VodReader>([this](VodReader::Unit&& unit) { takeUnit(std::move(unit)); }, m_options.audioOnly);
        m_reader->setAudioLanguage(m_options.audioLanguage);
        VodReader::Retries retries;
        retries.ahead = [this] { return ahead(); };
        retries.retrying = [this](int failed, double wait, double ahead, bool linkBack) {
            log("retry: %s", retryNote("file", failed, wait, ahead, linkBack).c_str());
        };
        bool ok = m_reader->openFile(*m_rangeFetcher, url, m_readStop, std::move(retries));
        m_fileRequests = m_reader->requests();
        {
            std::lock_guard<std::mutex> locker(m_lock);
            m_opening = false;
        }
        if (m_fileStop)
            return;
        if (!ok) {
            auto& failure = m_reader->failure();
            std::lock_guard<std::mutex> locker(m_lock);
            failLocked(failure.status, url, failure.body, "the file didn't open: " + m_reader->error());
            m_fileRunning = false;
            return;
        }
        opened = true;
        RangeFetcher::Counts after = m_rangeFetcher->counts();
        const char* server = !m_reader->rangeIgnored() ? ""
            : m_reader->keptWhole()                    ? ", the server sent the whole file for a range, kept whole"
                                                       : ", the server sends the whole file for every range, too long to keep";
        log("opened: %s, %.1f s; first packet after %.0f ms, %u reads, %.2f MB in%s", m_reader->streams().c_str(), m_reader->duration(),
            (now() - began) * 1000, after.requests - before.requests, megabytes(after.received - before.received), server);
        int window = m_reader->receiveBuffer();
        log("file reads: %.0f KB/s of media, %.2f MB ranges, up to %.0f s read ahead, plays with %.1f s ahead; socket receive buffer %s",
            m_reader->bytesPerSecond() / 1024, megabytes(static_cast<int64_t>(m_reader->rangeBytes())), kMaxAhead, m_fileStartAhead,
            window > 0 ? (std::to_string(window / 1024) + " KB").c_str() : "unknown");
        if (m_reader->audioTracks().size() > 1)
            log("audio: %s", m_reader->audioChoice().c_str());
        logNotes(*m_reader);
        {
            std::lock_guard<std::mutex> locker(m_lock);
            m_fileAudio.clear();
            for (auto& track : m_reader->audioTracks()) {
                Hls::Rendition rendition;
                rendition.name = std::string(codecName(track.audioCodec)) + " " + std::to_string(track.channels) + " ch";
                rendition.language = track.language;
                rendition.isDefault = track.isDefault;
                rendition.autoselect = true;
                rendition.channels = track.channels;
                m_fileAudio.push_back(std::move(rendition));
            }
            m_fileAudioChosen = m_reader->audioChosen();
        }
        ClipRung rung;
        if (m_options.limitFiles && m_reader->videoRung(rung)) {
            const ClipLimits& limits = m_options.fileLimits;
            std::string over = clipRungOver(rung, limits);
            log("clip rendition: %s, %s (limit %u lines, %.0f Mpx/s)", describeClipRung(rung).c_str(),
                over.empty() ? "plays" : ("refused, " + over).c_str(), limits.maxHeight, limits.maxPixelRate / 1e6);
            if (!over.empty()) {
                std::lock_guard<std::mutex> locker(m_lock);
                failLocked(0, url, "", "the clip is " + over + ", more than the console decodes");
                m_fileRunning = false;
                return;
            }
        }
    }
    int wanted = -1;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        std::swap(wanted, m_fileAudioWanted);
    }
    if (wanted >= 0 && m_reader->chooseAudio(wanted)) {
        {
            std::lock_guard<std::mutex> locker(m_lock);
            m_fileAudioChosen = wanted;
        }
        log("audio: now %s", m_reader->audioChoice().c_str());
    }
    // A file is timed from its first unit.
    double start = m_reader->start();
    {
        std::lock_guard<std::mutex> locker(m_lock);
        if (m_reader->duration() > 0)
            m_duration = m_reader->duration();
        m_hasVideo = m_reader->hasVideo() && !m_videoDropped;
        m_hasAudio = m_reader->hasAudio();
        m_sawVideo = m_sawVideo || m_hasVideo;
        m_sawAudio = m_sawAudio || m_hasAudio;
        m_offset = -start;
        m_offsetKnown = true;
        m_changed.notify_all();
    }
    // A seek while the file opened moves it once it's open.
    bool moved = false;
    {
        std::lock_guard<std::mutex> locker(m_lock);
        moved = takeRetargetLocked(seconds);
    }
    // The units read at open start the file, so only another start needs a seek.
    bool seekNeeded = !opened || seconds > 0 || moved;
    for (;;) {
        if (seekNeeded) {
            seekNeeded = false;
            if (m_reader->readStopped())
                log("a seek stopped a read partway, and the file reads again from where it lands");
            if (!m_reader->seek(start + seconds)) {
                if (m_fileStop)
                    return;
                auto& failure = m_reader->failure();
                std::lock_guard<std::mutex> locker(m_lock);
                if (takeRetargetLocked(seconds)) {
                    seekNeeded = true;
                    continue;
                }
                failLocked(failure.status, url, failure.body, "the file didn't seek: " + m_reader->error());
                m_fileRunning = false;
                return;
            }
        }
        bool held = false;
        std::string capNote;
        {
            std::unique_lock<std::mutex> locker(m_lock);
            m_changed.notify_all();
            while (!m_fileStop && !m_quit && !m_fileRetarget && m_demuxedEnd >= 0
                && (heldLocked() || m_demuxedEnd - clockLocked() >= kMaxAhead
                    || aheadCappedLocked(m_demuxedEnd - clockLocked(), capNote))) {
                if (heldLocked() && !m_heldLogged) {
                    m_heldLogged = true;
                    held = true;
                    break;
                }
                m_changed.wait_for(locker, std::chrono::milliseconds(50));
            }
            if (takeRetargetLocked(seconds)) {
                seekNeeded = true;
                continue;
            }
        }
        logReadAhead(capNote);
        if (held) {
            log("metadata only: holding the file after its first units, %.2f MB read", megabytes(m_rangeFetcher->counts().received - m_openCounts.received));
            continue;
        }
        if (m_fileStop)
            return;
        bool more = m_reader->next();
        m_fileRequests = m_reader->requests();
        if (more)
            continue;
        if (m_fileStop)
            return;
        std::lock_guard<std::mutex> locker(m_lock);
        if (takeRetargetLocked(seconds)) {
            seekNeeded = true;
            continue;
        }
        if (!m_reader->error().empty()) {
            auto& failure = m_reader->failure();
            failLocked(failure.status, url, failure.body, "the file didn't read: " + m_reader->error());
        } else {
            m_ended = true;
            if (m_duration <= 0 && m_offsetKnown)
                m_duration = std::max(m_demuxedEnd + m_offset, 0.0);
            m_changed.notify_all();
        }
        m_fileRunning = false;
        return;
    }
}

// Where playing is, in the playlist's or the file's seconds. At the end that's the duration, even
// when the last audio stops short of it.
double FfmpegBackend::currentTimeLocked() const
{
    if (m_state == State::Ended && !m_live && m_duration > 0)
        return m_duration;
    double time = m_clockValid && m_offsetKnown ? std::max(clockLocked() + m_offset, 0.0) : m_startTime;
    if (!m_live && m_duration > 0)
        time = std::min(time, m_duration);
    return time;
}

double FfmpegBackend::clockLocked() const
{
    if (!m_clockValid)
        return m_firstTime;
    if (!m_clockRunning)
        return m_clockTime;
    return m_clockTime + std::clamp(now() - m_clockStamp, 0.0, kClockSlack) * m_clockRate;
}

// On ProcUI's thread, so without m_lock, like stopDecoding().
void FfmpegBackend::foregroundReleased()
{
    m_foreground = false;
    m_changed.notify_all();
}

void FfmpegBackend::foregroundAcquired()
{
    std::lock_guard<std::mutex> locker(m_lock);
    m_foreground = true;
    m_changed.notify_all();
}

// HardwareH264 waits for the cleanup this sets off.
void FfmpegBackend::stopDecoding()
{
    m_decoderAllowed = false;
    m_foreground = false;
    m_changed.notify_all();
}

std::string FfmpegBackend::decodeState()
{
    std::string state = "decode thread " + m_phase.describe();
    std::string threads = m_watch.states();
    if (!threads.empty())
        state += "; " + threads;
    return state;
}

void FfmpegBackend::setUpAgain()
{
    std::lock_guard<std::mutex> locker(m_lock);
    m_decoderAllowed = true;
    ++m_setUpAgains;
    m_foreground = true;
    m_changed.notify_all();
}

bool FfmpegBackend::videoFrame(Present::VideoFrame& frame)
{
    std::lock_guard<std::mutex> locker(m_lock);
    ++m_screenCalls;
    if (m_decoderDown || !m_decoder) {
        m_changed.notify_all();
        return false;
    }
    // A stream with no video, audio_only on Twitch, leaves the box empty.
    if (m_hasAudio && !m_hasVideo)
        return false;
    // A picture from before the one up came out of the decoder too late to go up in its place.
    while (m_shownThisSession && !m_ready.empty() && m_ready.front().time < m_shownTime) {
        m_freeTextures.push_back(m_ready.front().texture);
        m_ready.pop_front();
        ++m_droppedCount;
        ++m_droppedTotal;
        ++m_framesDropped;
        ++m_counts.outOfOrder;
    }
    if (m_shownThisSession && m_clockRunning)
        ++m_stay;
    // The latest picture that's due, or while nothing from this session is up yet, the first there is.
    size_t take = m_picker.pick(
        inOrderLocked(), [&](size_t index) { return m_ready[index].time; }, clockLocked(), m_clockRunning, m_shownThisSession, now(),
        m_clockRate);
    // While leaving pictures out keeps video within kCatchUp of the clock, a decoded picture goes up
    // rather than being passed over, since the decoder's time on it is spent already.
    if (take > 1 && now() < m_catchingUpUntil && m_clockRunning && m_ready[take - 1].time > clockLocked() - kCatchUp)
        take = 1;
    int chosen = -1;
    double chosenTime = 0;
    for (size_t index = 0; index < take; ++index) {
        if (chosen >= 0) {
            m_freeTextures.push_back(chosen);
            ++m_droppedCount;
            ++m_droppedTotal;
            ++m_framesDropped;
            ++m_counts.dropped;
        }
        chosen = m_ready.front().texture;
        chosenTime = m_ready.front().time;
        m_ready.pop_front();
    }
    if (chosen >= 0) {
        if (m_shown >= 0)
            m_freeTextures.push_back(m_shown);
        m_shown = chosen;
        m_shownTime = chosenTime;
        m_shownAt = now();
        m_shownThisSession = true;
        if (m_stay) {
            ++m_counts.stays;
            m_counts.stayTotal += m_stay;
            m_counts.stayWorst = std::max(m_counts.stayWorst, m_stay);
        }
        m_stay = 0;
        ++m_shownCount;
        ++m_framesShown;
        ++m_counts.shown;
        if (m_clockRunning) {
            double offset = std::fabs(chosenTime - clockLocked());
            ++m_counts.offsets;
            m_counts.offsetTotal += offset;
            m_counts.offsetWorst = std::max(m_counts.offsetWorst, offset);
        }
        m_changed.notify_all();
    } else if (m_shown >= 0 && m_clockRunning)
        ++m_counts.repeated;
    if (m_shown < 0 || !m_decoder->picture(m_shown, frame))
        return false;
    frame.width = static_cast<int>(m_pictureWidth);
    frame.height = static_cast<int>(m_pictureHeight);
    if (frame.format == Present::PictureFormat::Nv12) {
        frame.matrix = m_pictureMatrix;
        frame.fullRange = m_pictureFull;
    }
    return true;
}

void FfmpegBackend::decodeLoop()
{
    bool open = false;
    // Flushed at the end of a stream, or failed: it takes a new setup to decode more.
    bool spent = false;
    bool needKeyframe = true;
    // A new session starts from the last keyframe at or before where it starts playing.
    bool seeking = true;
    unsigned decodedSinceSkip = kCatchUpGap;
    // The bytes in m_backlog, and whether it passed backlogLimit() and stays empty till the next
    // keyframe, since a resume from the middle of a group of pictures can't decode.
    uint64_t backlogBytes = 0;
    bool backlogOver = false;
    const uint64_t backlogMost = backlogLimit(m_aheadCap);

    std::unique_lock<std::mutex> locker(m_lock);
    unsigned session = m_session;
    unsigned load = m_load;
    unsigned flushes = m_videoFlushes;
    while (!m_quit) {
        // Each load takes the decoder at its first picture and gives it back at the next load.
        if (load != m_load) {
            load = m_load;
            if (open) {
                closeDecoder(locker);
                open = false;
            }
            giveBackDecoder(locker);
            m_backlog.clear();
            m_resume = false;
            continue;
        }
        // Without the foreground the decoder can't be called, so it ends as soon as the release
        // says so, and what came since the last keyframe decodes again once it's back. Without a
        // lease the owner says whether the app has it.
        if (!m_decoderAllowed || (!m_lease && !HardwareH264::shared().foreground())) {
            if (open) {
                closeDecoder(locker);
                open = false;
                m_resume = !m_backlog.empty();
            }
            needKeyframe = true;
            m_phase.set(DecodePhase::WaitingForForeground);
            m_changed.wait_for(locker, std::chrono::milliseconds(50));
            continue;
        }
        if (session != m_session) {
            session = m_session;
            needKeyframe = true;
            seeking = true;
            m_backlog.clear();
            m_resume = false;
            if (open && !spent)
                resetDecoderLocked();
        }
        if (flushes != m_videoFlushes) {
            flushes = m_videoFlushes;
            needKeyframe = true;
            m_backlog.clear();
            m_resume = false;
            if (open && !spent)
                resetDecoderLocked();
        }
        if (m_resume) {
            m_resume = false;
            m_dropBefore = std::max(m_dropBefore, clockLocked() - kPictureLead);
            for (auto unit = m_backlog.rbegin(); unit != m_backlog.rend(); ++unit)
                m_videoUnits.push_front(std::move(*unit));
            m_backlog.clear();
            continue;
        }
        if (m_state == State::Error) {
            m_videoUnits.clear();
            m_phase.set(DecodePhase::Stopped);
            m_changed.wait_for(locker, std::chrono::milliseconds(50));
            continue;
        }

        // The pictures held back to reorder come out once the last unit has gone in.
        if (m_ended && m_videoUnits.empty() && !m_videoDone) {
            if (open && !spent) {
                m_phase.set(DecodePhase::Flushing);
                locker.unlock();
                m_decoder->flush();
                locker.lock();
                m_phase.set(DecodePhase::Working);
                collectPictures();
                spent = true;
                // A seek during the flush started a session whose video isn't done.
                if (session != m_session)
                    continue;
            }
            m_videoDone = true;
            m_changed.notify_all();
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
            m_phase.set(m_videoUnits.empty() ? DecodePhase::WaitingForUnit : DecodePhase::WaitingForTexture);
            m_changed.wait_for(locker, std::chrono::milliseconds(50));
            continue;
        }

        if (seeking && m_offsetKnown) {
            double target = m_startTime - m_offset;
            auto later = std::find_if(
                m_videoUnits.begin() + 1, m_videoUnits.end(), [](const VodReader::Unit& unit) { return unit.keyframe; });
            if (later != m_videoUnits.end() && later->time <= target) {
                m_videoUnits.erase(m_videoUnits.begin(), later);
                continue;
            }
            if (m_videoUnits.front().keyframe && m_videoUnits.front().time > target)
                seeking = false;
        }

        VodReader::Unit& front = m_videoUnits.front();
        // A picture nothing refers to can be left out: before where the session starts playing it
        // would never go up, and while pictures come out late it's the one that costs nothing to
        // lose. Nothing else changes for the decoder, since frame_num only moves on after a
        // reference picture.
        if (!front.keyframe && !front.reference && !needKeyframe) {
            bool leadIn = front.time < firstShownLocked();
            bool catchUp = m_catchUpArmed && decodedSinceSkip >= kCatchUpGap;
            if (leadIn || catchUp) {
                if (!leadIn) {
                    m_catchUpArmed = false;
                    m_catchingUpUntil = now() + kCatchingUp;
                    decodedSinceSkip = 0;
                    ++m_catchUpSkips;
                    ++m_counts.catchUpSkips;
                    if (m_decoder && m_decoder->leftOut(front).type == 'B') {
                        ++m_catchUpB;
                        ++m_counts.catchUpB;
                    }
                }
                m_videoUnits.pop_front();
                continue;
            }
        }
        bool behind = m_clockRunning && front.time < clockLocked() - kBehind;
        // With the stream's last unit in and no keyframe left to jump to, what's left still decodes.
        if (behind && !needKeyframe && m_ended
            && std::none_of(m_videoUnits.begin(), m_videoUnits.end(), [](const VodReader::Unit& unit) { return unit.keyframe; }))
            behind = false;
        if (!front.keyframe && (needKeyframe || behind)) {
            bool jump = behind && !needKeyframe;
            double late = clockLocked() - front.time;
            // Popped before the log unlocks, since a seek in that time empties the queue.
            m_videoUnits.pop_front();
            if (jump) {
                needKeyframe = true;
                if (open && !spent)
                    resetDecoderLocked();
                ++m_skips;
                locker.unlock();
                log("video %.2f s behind the clock, past what leaving pictures out catches up, jumps to the next keyframe", late);
                locker.lock();
            }
            continue;
        }
        if (front.keyframe
            && (!open || spent || front.videoCodec != m_codec
                || (front.width && (front.width != m_pictureWidth || front.height != m_pictureHeight)))) {
            if (!front.width || !front.height) {
                m_videoUnits.pop_front();
                continue;
            }
            if (open) {
                closeDecoder(locker);
                open = false;
                continue;
            }
            VideoCodec codec = front.videoCodec;
            uint32_t width = front.width;
            uint32_t height = front.height;
            int opened = openDecoder(locker, codec, width, height);
            if (!opened) {
                m_phase.set(DecodePhase::WaitingForForeground);
                m_changed.wait_for(locker, std::chrono::milliseconds(50));
                continue;
            }
            if (opened == kDecoderNotForThis && codec == VideoCodec::H264 && stepDownLocked(locker, width, height))
                continue;
            if (opened == kDecoderNotForThis && m_hasAudio && soundOnlyFallback()) {
                dropVideoLocked(locker, codec, width, height);
                continue;
            }
            if (opened < 0) {
                failLocked(0, m_url, "", "the video decoder didn't start");
                m_videoUnits.clear();
                continue;
            }
            open = true;
            spent = false;
            if (m_decoder == m_software.get()) {
                double megabytes = static_cast<double>(m_software->pool().bytes()) / (1024 * 1024);
                std::string name = m_software->name();
                locker.unlock();
                log("decoding %ux%u %s in software with %s, %d pictures in %.1f MB", width, height, codecLabel(codec), name.c_str(),
                    kTextures, megabytes);
            } else {
                locker.unlock();
                log("decoding %ux%u", width, height);
            }
            locker.lock();
            continue;
        }

        // The console decoder's pictures take the matrix and range the last keyframe's SPS said.
        if (front.keyframe && front.width)
            Present::yuvLook(front.matrix, front.fullRange, m_pictureMatrix, m_pictureFull);
        int texture = m_freeTextures.front();
        m_freeTextures.pop_front();
        m_textureSession[texture] = session;
        VodReader::Unit unit = std::move(front);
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
        m_phase.set(DecodePhase::Decoding);
        m_inDecoder = unit.time;
        m_decoding = true;
        locker.unlock();
        int result = m_decoder->decode(unit, texture);
#ifdef __WIIU__
        wiiu_threads_video_picture();
#endif
        locker.lock();
        m_phase.set(DecodePhase::Working);
        m_decoding = false;
        if (result == WIIU_DECODER_NO_PICTURE)
            m_freeTextures.push_front(texture);
        else if (result == WIIU_DECODER_NOT_NOW) {
            // Turned down by a release, or after one that gave up with the decoder in use. The
            // decoder gets set up again, and the backlog decodes again with this unit after it.
            m_freeTextures.push_front(texture);
            m_videoUnits.push_front(std::move(unit));
            if (open) {
                closeDecoder(locker);
                open = false;
            }
            m_resume = !m_backlog.empty();
            needKeyframe = true;
            continue;
        } else if (result && m_decoder->refused()) {
            // The stream itself can't play, so it ends here once instead of failing at every keyframe.
            std::string reason = m_decoder->refused();
            closeDecoder(locker);
            open = false;
            m_videoUnits.clear();
            failLocked(0, m_url, "", "the video can't play: " + reason);
            locker.unlock();
            log("the video can't play: %s", reason.c_str());
            locker.lock();
            continue;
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
        if (!result || result == WIIU_DECODER_NO_PICTURE) {
            if (unit.keyframe) {
                m_backlog.clear();
                backlogOver = false;
            }
            if (m_backlog.empty())
                backlogBytes = 0;
            if (!backlogOver) {
                backlogBytes += unitBytes(unit);
                m_backlog.push_back(std::move(unit));
            }
            if (!backlogOver && backlogBytes > backlogMost) {
                backlogOver = true;
                m_backlog.clear();
                double at = clockLocked() + m_offset;
                locker.unlock();
                log("dropped the units since the last keyframe at %.1f s: past %.1f MB, a HOME resume waits for the next one", at,
                    megabytes(static_cast<int64_t>(backlogMost)));
                locker.lock();
            }
        }
        collectPictures();
    }
    if (open)
        closeDecoder(locker);
    giveBackDecoder(locker);
    m_phase.set(DecodePhase::Stopped);
}

std::unique_ptr<SoftwareCodec> FfmpegBackend::softwareCodecFor(VideoCodec codec)
{
    if (m_options.softwareCodec)
        return m_options.softwareCodec(codec);
    if (codec == VideoCodec::H264 && m_fakeVideo)
        return std::make_unique<FakeCodec>();
    if (codec == VideoCodec::Mpeg2)
        return FfmpegVideoCodec::make(codec);
    return nullptr;
}

int FfmpegBackend::openDecoder(std::unique_lock<std::mutex>& locker, VideoCodec codec, uint32_t width, uint32_t height)
{
    std::unique_ptr<SoftwareCodec> softwareCodec = softwareCodecFor(codec);
    if (!softwareCodec && codec != VideoCodec::H264) {
        locker.unlock();
        log("no decoder for %s video", codecLabel(codec));
        locker.lock();
        return -1;
    }
    // One decoder at a time: a load that goes from one kind to the other gives the last one back.
    if (softwareCodec ? m_lease != nullptr : m_software != nullptr)
        giveBackDecoder(locker);
    if (softwareCodec) {
        auto software = std::make_unique<SoftwareVideo>(std::move(softwareCodec), [this](const std::string& line) {
            log("%s", line.c_str());
        });
        m_phase.set(DecodePhase::SettingUp);
        locker.unlock();
        int result = software->setup(static_cast<int>(width), static_cast<int>(height), kTextures, kMaxUnit);
        locker.lock();
        m_phase.set(DecodePhase::Working);
        if (result) {
            locker.unlock();
            log("the software video decoder didn't set up for %ux%u", width, height);
            locker.lock();
            return -1;
        }
        m_decoder = nullptr;
        std::swap(m_software, software);
        locker.unlock();
        software.reset();
        locker.lock();
        m_decoder = m_software.get();
        m_codec = codec;
        startPictures(width, height);
        return 1;
    }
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
        m_phase.set(DecodePhase::Working);
        if (!lease && moved())
            return 0;
        if (!lease) {
            locker.unlock();
            log("another player kept the video decoder");
            locker.lock();
            return kDecoderKept;
        }
        m_lease = std::move(lease);
        m_hardware = std::make_unique<LeaseVideo>(*m_lease);
    }
    m_phase.set(DecodePhase::SettingUp);
    unsigned setUpAgains = m_setUpAgains;
    locker.unlock();
    int result = m_lease->setup(static_cast<int>(width), static_cast<int>(height), kTextures, kMaxUnit);
    locker.lock();
    m_phase.set(DecodePhase::Working);
    if (result) {
        // An acquire that came during the setup may have followed the release that turned it down,
        // so it goes again. A lease taken without the foreground sets up once setUpAgain() says it
        // can, and setUpAgain() takes m_lock, so it can't come between these.
        if (m_setUpAgains != setUpAgains)
            return 0;
        if (!HardwareH264::shared().foreground()) {
            m_decoderAllowed = false;
            return 0;
        }
        return -1;
    }
    m_decoder = m_hardware.get();
    m_codec = codec;
    startPictures(width, height);
    return 1;
}

bool FfmpegBackend::gapless()
{
    static const bool on = [] {
        const char* value = getenv("PLAYER_GAPLESS");
        return !value || strcmp(value, "0");
    }();
    return on;
}

bool FfmpegBackend::soundOnlyFallback()
{
    const char* value = getenv("PLAYER_SOUND_ONLY_FALLBACK");
    return !value || strcmp(value, "0");
}

void FfmpegBackend::dropVideoLocked(std::unique_lock<std::mutex>& locker, VideoCodec codec, uint32_t width, uint32_t height)
{
    m_videoDropped = true;
    m_hasVideo = false;
    m_sawVideo = false;
    m_videoUnits.clear();
    giveBackDecoder(locker);
    m_changed.notify_all();
    locker.unlock();
    log("sound only: the %ux%u %s picture can't decode, so the sound plays alone", width, height, codecLabel(codec));
    locker.lock();
}

bool FfmpegBackend::stepDownLocked(std::unique_lock<std::mutex>& locker, uint32_t width, uint32_t height)
{
    if (!m_stream || m_file)
        return false;
    uint64_t pixels = static_cast<uint64_t>(width) * height;
    const Hls::Variant* smaller = nullptr;
    for (auto& variant : m_variants) {
        if (variant.audioOnly || !variant.width || !variant.height || static_cast<uint64_t>(variant.width) * variant.height >= pixels)
            continue;
        if (!smaller || variant.bandwidth > smaller->bandwidth)
            smaller = &variant;
    }
    if (!smaller)
        return false;
    uint32_t smallerWidth = smaller->width;
    uint32_t smallerHeight = smaller->height;
    m_stream->refusePictures(width, height);
    double position = currentTimeLocked();
    if (!seekStreamLocked(position, false, -1))
        return false;
    m_autoQuality = true;
    locker.unlock();
    log("stepped down: the %ux%u picture can't decode, so the stream leaves that size and bigger out and goes on from %.1f s "
        "at %ux%u or smaller",
        width, height, position, smallerWidth, smallerHeight);
    locker.lock();
    return true;
}

void FfmpegBackend::startPictures(uint32_t width, uint32_t height)
{
    m_freeTextures.clear();
    for (int texture = 0; texture < kTextures; ++texture)
        m_freeTextures.push_back(texture);
    std::fill(m_textureSession.begin(), m_textureSession.end(), 0);
    m_ready.clear();
    m_shown = -1;
    m_pictureWidth = width;
    m_pictureHeight = height;
    m_decoderDown = false;
}

void FfmpegBackend::closeDecoder(std::unique_lock<std::mutex>& locker)
{
    m_phase.set(DecodePhase::Closing);
    m_decoderDown = true;
    // The screen's frames run one after another, each waiting for the GPU to finish before it
    // returns, so a call that finds the decoder down means the frame that last drew a picture is
    // done with it. No call for a tenth of a second means the screen isn't drawing video at all.
    // Without the foreground the screen draws nothing, and a release is waiting.
    unsigned calls = m_screenCalls;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
    while (m_foreground && m_decoderAllowed && m_screenCalls == calls && std::chrono::steady_clock::now() < deadline)
        m_changed.wait_until(locker, deadline);
    m_freeTextures.clear();
    m_ready.clear();
    m_shown = -1;
    m_pictureWidth = 0;
    m_pictureHeight = 0;
    locker.unlock();
    m_decoder->cleanup();
    locker.lock();
    m_phase.set(DecodePhase::Working);
    m_changed.notify_all();
}

// With the decoder closed. The lease comes off under m_lock, so the screen's thread never finds it
// half gone, and goes back outside it, since giving it back waits for any release or acquire the
// owner is calling this backend from, and setUpAgain() takes m_lock.
void FfmpegBackend::giveBackDecoder(std::unique_lock<std::mutex>& locker)
{
    if (m_software) {
        m_decoderDown = true;
        m_decoder = nullptr;
        auto software = std::move(m_software);
        locker.unlock();
        software.reset();
        locker.lock();
    }
    if (!m_lease)
        return;
    m_phase.set(DecodePhase::GivingBack);
    m_decoderDown = true;
    m_decoder = nullptr;
    m_hardware.reset();
    auto lease = std::move(m_lease);
    locker.unlock();
    lease.reset();
    locker.lock();
    m_phase.set(DecodePhase::Working);
    // The next lease hears about the foreground from HardwareH264, or finds out at setup. Set only
    // once the lease is back, since a release can still reach this backend until then.
    m_decoderAllowed = true;
}

// Takes the pictures the decoder put out, in time order, and gives back the textures of any left
// over from an earlier session and of any from before where this one starts playing, which only
// got decoded for the pictures after them.
void FfmpegBackend::resetDecoderLocked()
{
    std::vector<int> given;
    m_decoder->reset(given);
    for (int texture : given)
        m_freeTextures.push_back(texture);
}

void FfmpegBackend::collectPictures()
{
    double target = firstShownLocked();
    int texture;
    double time;
    while (m_decoder->takeOutput(&texture, &time)) {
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
        m_decodeCap.picture();
        if (m_catchUp && m_clockRunning && time < clockLocked() - kCatchUp)
            m_catchUpArmed = true;
    }
    m_changed.notify_all();
}

double FfmpegBackend::firstShownLocked() const
{
    double target = m_offsetKnown ? m_startTime - m_offset - kPictureLead : -std::numeric_limits<double>::infinity();
    return std::max(target, m_dropBefore);
}

size_t FfmpegBackend::inOrderLocked() const
{
    if (m_freeTextures.empty())
        return m_ready.size();
    double floor = m_decoding ? m_inDecoder : std::numeric_limits<double>::infinity();
    for (size_t index = 0; index < kOrderAhead && index < m_videoUnits.size(); ++index)
        floor = std::min(floor, m_videoUnits[index].time);
    size_t count = 0;
    while (count < m_ready.size() && m_ready[count].time <= floor)
        ++count;
    return count;
}

void FfmpegBackend::audioLoop()
{
    std::unique_ptr<AudioDecoder> decoder;
    const char* decoderName = "AAC";
    auto output = std::make_unique<AudioOutput>();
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
    std::vector<AudioFrame> frames;
    // The last unit's samples, interleaved 16-bit in the decoder's layout, which AudioOutput takes
    // and AX's rows fold, and what they are.
    std::vector<int16_t> decoded;
    uint32_t decodedRate = 0;
    uint32_t decodedChannels = 0;
    Audio::Layout decodedLayout;
    // A decoded unit in a new rate or layout, waiting for the output to play out what it has.
    VodReader::Unit heldUnit;
    bool holding = false;
    // Where the output's frames are in the stream's time, at the rate each one plays at. Without
    // audio the clock runs on the system's time instead, from base.
    RateTimeline timeline;
    RateResampler resampler;
    double base = 0;
    bool baseSet = false;
    double wallLast = 0;
    // Where the output had played to when it last moved on, and when that was.
    AudioFeed::StuckWatch stuckWatch;
    // Set when the voices never moved again after the restarts: the sound goes unplayed till the next
    // session, and the clock runs on the system's time.
    bool audioOff = false;
    // Set when the sound has all played and pictures are still to come: the clock runs on the
    // system's time till the last one is shown.
    bool audioSpent = false;
    AudioFeed::OpenSettle openSettle;
    unsigned decodeFailures = 0;
    unsigned silentUnits = 0;
    unsigned underrunsSeen = 0;
    unsigned underrunsCounted = 0;
    double statsAt = now();
    // A call into the hardware decoder that stops answering while the app has the foreground fails
    // the load, since its thread can't be freed. PLAYER_DECODE_WAIT=<s> sets the bound, 0 waits on.
    DecoderWatch decoderWatch;
    // How long the loop waits between passes with no data coming, and what its waits ended on.
    const unsigned feedBackstop = AudioFeed::backstopFromEnvironment();
    AudioFeed::WaitCount waitCount;
    const double decodeBound = DecoderWatch::boundFromEnvironment();
    // Gapless: samples that go to the output before pcm, the end of this load's sound decoded at an
    // early end or the last load's tail taken over with its output, and the frames of them written.
    std::vector<int16_t> rest;
    size_t restDone = 0;
    // The output frame a taken-over tail ends at, and the clock's start until it gets there.
    uint64_t tailEnd = 0;
    double clockFloor = -1;
    // This session ended early.
    bool earlyEnded = false;
    auto restLeft = [&] { return channels ? rest.size() / channels - restDone : 0; };
    // The output and what's left to write go to AudioHandoff when a session goes after an early end:
    // a new load, the backend's end, or a seek, which is how a looping element starts over.
    auto parkOrClose = [&] {
        if (earlyEnded && !tap && channels && (restLeft() || pcmDone * channels < pcm.size() || output->queued())) {
            std::vector<int16_t> left(rest.begin() + restDone * channels, rest.end());
            left.insert(left.end(), pcm.begin() + pcmDone * channels, pcm.end());
            double seconds = static_cast<double>(left.size() / channels + output->queued()) / rate;
            AudioHandoff::shared().park(std::move(output), rate, layout, std::move(left));
            output = std::make_unique<AudioOutput>();
            log("gapless: parked the output with %.2f s of sound to play", seconds);
        } else
            output->close();
        rest.clear();
        restDone = 0;
        tailEnd = 0;
        clockFloor = -1;
        earlyEnded = false;
    };

    // Set by a decodeUnit whose decoder didn't open, for the load to fail with.
    std::string openFailure;
    auto decodeUnit = [&](const VodReader::Unit& unit) {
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
            if (decoder->open(unit.codec, unit.config, unit.sampleRate, unit.channels))
                log("audio: %s decoder open, %s", decoderName, unit.config.empty() ? "config from each frame's header" : "config from the container");
            else {
                log("the %s decoder didn't open: %s", decoderName, decoder->error().c_str());
                openFailure = std::string("the ") + decoderName + " decoder didn't open: " + decoder->error();
                decoder.reset();
            }
        }
        frames.clear();
        bool ok = decoder && decoder->decode(unit.data.data(), unit.data.size(), AudioFrame::NoPts, frames, unit.skipStart, unit.skipEnd);
        if (decoder && !ok && ++decodeFailures <= 5)
            log("an %s frame didn't decode: %s", decoderName, decoder->error().c_str());
        decoded.clear();
        size_t wanted = 0;
        for (auto& frame : frames)
            wanted += static_cast<size_t>(frame.samples) * frame.channels;
        decoded.reserve(wanted);
        decodedRate = 0;
        decodedChannels = 0;
        decodedLayout = Audio::Layout();
        for (auto& frame : frames) {
            if (!frame.channels
                || (decodedChannels && (frame.channels != decodedChannels || frame.sampleRate != decodedRate || frame.layout != decodedLayout)))
                continue;
            decodedRate = frame.sampleRate;
            decodedChannels = frame.channels;
            decodedLayout = frame.layout;
            appendInterleavedPcm16(decoded, frame.samples, frame.channels, [&](size_t channel) { return frame.channel(channel); });
        }
        return ok;
    };

    std::unique_lock<std::mutex> locker(m_lock);
    unsigned session = m_session;
    while (!m_quit) {
        if (session != m_session) {
            session = m_session;
            locker.unlock();
            parkOrClose();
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
            resampler.reset();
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
            output->setVolume(static_cast<float>(outputVolume));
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
                rest.clear();
                restDone = 0;
                holding = false;
                break;
            }
            if (outputOpen && restLeft()) {
                size_t count = restLeft();
                locker.unlock();
                size_t took = output->write(rest.data() + restDone * channels, count);
                locker.lock();
                restDone += took;
                if (session != m_session) {
                    stale = true;
                    break;
                }
                if (took < count)
                    break;
                continue;
            }
            if (outputOpen && pcmDone * channels < pcm.size()) {
                size_t count = pcm.size() / channels - pcmDone;
                locker.unlock();
                uint64_t at = output->written();
                size_t took = output->write(pcm.data() + pcmDone * channels, count);
                if (tap) {
                    if (tapFresh)
                        tap->restart();
                    tapFresh = false;
                    const int16_t* tapped = pcm.data() + pcmDone * channels;
                    uint32_t tappedChannels = channels;
                    if (!layout.plain()) {
                        tapStereo.resize(took * 2);
                        layout.fold(tapped, took, tapStereo.data(), output->lfeMixed());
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
                if (took < count)
                    break;
                continue;
            }
            if (holding ? output->queued() > 0 : m_audioUnits.empty() || (outputOpen && !output->space()))
                break;
            if (!outputOpen && !openSettle.mayOpen(now()))
                break;
            VodReader::Unit unit;
            bool ok = true;
            if (holding) {
                unit = std::move(heldUnit);
                holding = false;
                locker.unlock();
            } else {
                unit = std::move(m_audioUnits.front());
                m_audioUnits.pop_front();
                if (unit.opensDecoder)
                    m_audioOpener = { true, unit.codec, unit.config, unit.sampleRate, unit.channels };
                locker.unlock();
                ok = decodeUnit(unit);
            }
            bool changed = outputOpen && (decodedRate != rate || decodedChannels != channels || decodedLayout != layout);
            // Opening the output again drops what it has queued, so a new rate or layout waits for
            // that to play out.
            if (ok && decodedChannels && changed && output->queued() > 0) {
                locker.lock();
                if (session != m_session) {
                    stale = true;
                    break;
                }
                heldUnit = std::move(unit);
                holding = true;
                break;
            }
            bool reopen = ok && decodedChannels && (!outputOpen || changed);
            // Where the old output played out to, for the new one to carry on from.
            double carried = reopen && outputOpen ? timeline.timeAt(output->written()) : -1;
            AudioHandoff::Parked taken;
            if (reopen && !outputOpen && !tap && gapless() && m_file && !m_live && !m_hasVideo)
                taken = AudioHandoff::shared().adopt(decodedRate, decodedLayout);
            bool adopted = taken.output != nullptr;
            if (adopted)
                output = std::move(taken.output);
            bool opened = reopen && (adopted || output->open(decodedRate, decodedLayout));
            if (adopted)
                log("gapless: took over the last load's output, %.2f s of its sound still to play",
                    static_cast<double>(taken.tail.size() / decodedChannels + output->queued()) / decodedRate);
            if (reopen && !opened)
                log("the audio output didn't open: %s", output->error().c_str());
            else if (opened && !adopted) {
                log("audio: %s PCM at %u Hz, %u ch (%s), out to the voices", decoderName, decodedRate, decodedChannels,
                    decodedLayout.names().c_str());
                if (decoder && decoder->folded())
                    log("audio: %s", decoder->foldNote().c_str());
            }
            locker.lock();
            if (session != m_session) {
                stale = true;
                break;
            }
            if (reopen && !opened) {
                failLocked(0, m_url, "", "the audio output didn't open: " + output->error());
                break;
            }
            if (!openFailure.empty()) {
                failLocked(0, m_url, "", openFailure);
                break;
            }
            // A frame that doesn't decode leaves a gap, which the next one fills with silence. Audio
            // that never decodes never starts the clock, so the load fails instead.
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
                underrunsCounted = 0;
                outputPlaying = false;
                appliedVolume = -1;
                tapFresh = true;
                rate = decodedRate;
                channels = decodedChannels;
                layout = decodedLayout;
                baseSet = baseSet && carried >= 0;
                if (baseSet)
                    timeline.reset(0, carried, m_playRate, rate);
                resampler.reset();
                if (adopted) {
                    // This load's first frame goes after the tail, and the clock waits there.
                    rest = std::move(taken.tail);
                    restDone = 0;
                    tailEnd = output->written() + restLeft();
                    clockFloor = std::max(unit.time, target);
                    timeline.reset(tailEnd, clockFloor, m_playRate, rate);
                    baseSet = true;
                    m_clockTime = clockFloor;
                    outputPlaying = true;
                }
            }
            if (!baseSet) {
                double start = std::max(unit.time, target);
                timeline.reset(0, start, m_playRate, rate);
                baseSet = true;
                m_clockTime = start;
            }

            // Where this frame's first sample belongs against where the next one written goes, in
            // the stream's seconds. A hole gets silence that plays its length at the rate, and the
            // frame goes out at the rate, from the next frame written on.
            size_t count = decoded.size() / channels;
            uint64_t next = output->written() + restLeft();
            double playRate = m_playRate;
            timeline.mark(next, playRate);
            double early = unit.time - timeline.timeAt(next);
            pcm.clear();
            pcmDone = 0;
            if (AudioFeed::fillsGap(early)) {
                pcm.assign(static_cast<size_t>(std::llround(early * rate / playRate)) * channels, 0);
                ++m_gaps;
            }
            size_t cut = AudioFeed::cutFrames(early, rate, count);
            resampler.run(decoded.data() + cut * channels, count - cut, channels, playRate, pcm);
        }
        if (stale)
            continue;

        if (baseSet) {
            double time = now();
            if (m_hasAudio && outputOpen && !audioSpent) {
                uint64_t played = output->played();
                m_clockTime = timeline.timeAt(played);
                m_clockRate = timeline.rateAt(played);
                timeline.forget(played);
                if (clockFloor >= 0 && played < tailEnd)
                    m_clockTime = clockFloor;
                if (tap && !tapFresh)
                    tap->played(played);
                // A voice that stops moving while it plays holds the clock and the pictures still,
                // with audio queued, which no stall catches.
                bool watching = outputPlaying && m_foreground && !output->held() && output->queued();
                auto act = stuckWatch.look(watching, played, time);
                if (act != AudioFeed::StuckWatch::Act::Wait) {
                    bool giveUp = act == AudioFeed::StuckWatch::Act::GiveUp;
                    // Past the last packet nothing opens the output again, so the rest plays out on
                    // the system's time to the end.
                    bool lastPacket = m_ended && m_audioUnits.empty() && !holding && !restLeft();
                    std::string voices = output->describe();
                    double at = currentTimeLocked();
                    double queued = static_cast<double>(output->queued()) / rate;
                    locker.unlock();
                    unsigned closed = AudioOutput::closeLeftOpen();
                    char sections[64] = "";
                    if (closed)
                        snprintf(sections, sizeof(sections), ", %u AX user sections left open closed", closed);
                    if (giveUp)
                        log("the audio stopped moving at %.2f s again after %u restarts, so it plays on without sound till the next seek, "
                            "the clock on the system's time%s (%s)",
                            at, PlayerTuning::kAudioStuckRestarts, sections, voices.c_str());
                    else if (lastPacket)
                        log("the audio stopped moving at %.2f s past its last packet, so the rest plays out on the system's time%s (%s)",
                            at, sections, voices.c_str());
                    else
                        log("the audio stopped moving at %.2f s with %.2f s of it queued, so it starts again%s (%s)", at, queued, sections,
                            voices.c_str());
                    output->close();
                    locker.lock();
                    outputOpen = false;
                    outputPlaying = false;
                    pcm.clear();
                    pcmDone = 0;
                    if (giveUp)
                        audioOff = true;
                    else if (lastPacket)
                        audioSpent = true;
                    else {
                        baseSet = false;
                        stuckWatch.restart(time);
                    }
                    continue;
                }
            } else if ((!m_hasAudio || audioOff || audioSpent) && m_state == State::Playing && m_foreground) {
                m_clockTime += (time - wallLast) * m_playRate;
                m_clockRate = m_playRate;
            }
            wallLast = time;
            m_clockStamp = time;
            m_clockValid = true;

            // The decoder's share of the pictures the clock needs at the rate, and the rate that
            // plays once the cap or the page's rate moved.
            bool steady = m_state == State::Playing && m_clockRunning && m_hasVideo && !m_videoDropped && m_shownThisSession;
            m_decodeCap.look(time, m_clockTime, steady, m_clockRate, m_frameRate.fps());
            std::string rateLine;
            updateRateLocked(rateLine);
            if (!rateLine.empty()) {
                locker.unlock();
                log("%s", rateLine.c_str());
                locker.lock();
                continue;
            }

            double end = m_hasAudio ? m_audioEnd : m_demuxedEnd;
            // A picture from this session, or none to come, as after a seek past the last one.
            bool picture = (m_hasAudio && !m_hasVideo) || !m_ready.empty() || m_shownThisSession || m_videoDone;
            double startAhead = kStartAhead;
            if (m_file)
                startAhead = std::min(m_fileStartAhead * (1 + m_loadStalls), kFileStartMost);
            bool enough = picture && (m_ended || end - m_clockTime >= startAhead);
            bool more = !m_audioUnits.empty() || pcmDone * channels < pcm.size() || holding || restLeft();
            // Sound past its output, spent or stuck after the last packet, runs on the system's time.
            double queued = m_hasAudio && !audioOff && !audioSpent ? (outputOpen ? static_cast<double>(output->queued()) / rate : 0)
                                                                   : end - m_clockTime;
            // Started at the very end, with nothing left to show or play.
            bool finished = m_ended && !more && queued <= 0 && (!m_hasVideo || m_videoDone) && m_ready.empty();
            if ((m_state == State::Loading || m_state == State::Buffering) && !enough && finished) {
                m_state = State::Ended;
                m_paused = true;
            } else if (m_state == State::Loading && enough)
                m_state = m_paused ? State::Ready : State::Playing;
            else if (m_state == State::Buffering && enough) {
                m_state = m_paused ? State::Paused : State::Playing;
                if (m_stalledAt >= 0) {
                    double waited = time - m_stalledAt;
                    double ahead = end - m_clockTime;
                    m_stalledAt = -1;
                    locker.unlock();
                    log("stall over after %.1f s, %.1f s ahead", waited, ahead);
                    locker.lock();
                    continue;
                }
            } else if (m_state == State::Playing && m_ended && !earlyEnded && !holding && !tap && outputOpen && gapless() && m_file
                && !m_live && !m_hasVideo && m_hasAudio && m_duration >= m_gaplessShortest && m_audioEnd - m_clockTime <= m_gaplessLead && m_audioEnd - m_clockTime > kAudioLow) {
                // Gapless: the rest of the sound gets decoded now and the element ends, so the page
                // can load the next one while this plays out. A new load takes the output over.
                std::deque<VodReader::Unit> units = std::move(m_audioUnits);
                m_audioUnits.clear();
                double lead = m_audioEnd - m_clockTime;
                double restRate = m_playRate;
                locker.unlock();
                // After a taken-over tail that isn't all written yet.
                rest.erase(rest.begin(), rest.begin() + restDone * channels);
                restDone = 0;
                rest.insert(rest.end(), pcm.begin() + pcmDone * channels, pcm.end());
                pcm.clear();
                pcmDone = 0;
                for (auto& unit : units) {
                    if (!decodeUnit(unit) || decodedRate != rate || decodedChannels != channels || decodedLayout != layout)
                        break;
                    resampler.run(decoded.data(), decoded.size() / channels, channels, restRate, rest);
                }
                log("gapless: ended %.2f s early, %.2f s of sound decoded to play out", lead, static_cast<double>(restLeft()) / rate);
                locker.lock();
                if (session != m_session)
                    continue;
                earlyEnded = true;
                m_state = State::Ended;
                m_paused = true;
                continue;
            } else if (m_state == State::Playing && !more && queued < kAudioLow) {
                if (!m_ended) {
                    m_state = State::Buffering;
                    ++m_stalls;
                    ++m_loadStalls;
                    m_stalledAt = time;
                    double at = clockLocked() + m_offset;
                    double next = m_file ? std::min(m_fileStartAhead * (1 + m_loadStalls), kFileStartMost) : kStartAhead;
                    unsigned count = m_loadStalls;
                    locker.unlock();
                    log("stalled at %.1f s, %u in this load, plays again with %.1f s ahead", at, count, next);
                    locker.lock();
                    continue;
                } else if (queued <= 0) {
                    // Video that runs past the sound plays out first. The demuxed end bounds it, for
                    // a decoder that never says it's done.
                    bool videoLeft = m_hasVideo && !m_videoDropped && !(m_videoDone && m_ready.empty()) && m_clockTime < m_demuxedEnd;
                    if (m_hasAudio && videoLeft)
                        audioSpent = true;
                    else {
                        m_state = State::Ended;
                        m_paused = true;
                    }
                }
            }
            if (m_state == State::Ready || m_state == State::Paused || m_state == State::Playing) {
                m_presenting = true;
                m_seeksLanded = m_seeksAsked;
            } else if (m_state == State::Ended)
                m_seeksLanded = m_seeksAsked;
            if (m_seekAskedAt >= 0 && m_seeksLanded == m_seeksAsked && m_state != State::Error) {
                double took = time - m_seekAskedAt;
                double target = m_seekTarget;
                const char* how = m_seekHow;
                unsigned replaced = m_seekReplaced;
                m_seekAskedAt = -1;
                m_seekReplaced = 0;
                locker.unlock();
                if (replaced)
                    log("seek to %.1f s landed after %.0f ms, %s, the last of %u", target, took * 1000, how, replaced + 1);
                else
                    log("seek to %.1f s landed after %.0f ms, %s", target, took * 1000, how);
                locker.lock();
                continue;
            }
        }

        bool playing = m_state == State::Playing && m_foreground;
        // An early end and a taken-over tail play out whatever the element does.
        bool draining = outputOpen && m_foreground
            && ((earlyEnded && (restLeft() || output->queued())) || (clockFloor >= 0 && output->played() < tailEnd));
        bool sounding = (playing && !audioSpent) || draining;
        if (outputOpen && sounding != outputPlaying) {
            if (sounding)
                output->play();
            else
                output->pause();
            outputPlaying = sounding;
        }
        m_clockRunning = baseSet && (m_hasAudio && !audioSpent ? outputPlaying : playing);
        if (outputOpen) {
            unsigned underruns = output->underruns();
            m_counts.underruns += underruns - underrunsCounted;
            underrunsCounted = underruns;
        }
        m_health.publish(playing, m_hasAudio, m_hasVideo, outputOpen ? output->queued() : 0, rate / 10, m_ready.size(),
            outputOpen ? output->underruns() : 0, m_droppedTotal, !m_decoderDown && m_decoder && m_decoder->software());

        if (m_opening && m_rangeFetcher && m_state == State::Loading) {
            double at = now();
            RangeFetcher::Counts counts = m_rangeFetcher->counts();
            int64_t bytes = counts.received - m_openCounts.received;
            if (bytes != m_openBytes) {
                m_openBytes = bytes;
                m_openProgressAt = at;
            }
            double stall = m_options.openStall;
            if (stall > 0 && at - m_openProgressAt >= stall) {
                // The same end as a request that failed: the element gets its error and the app its
                // dialog, and stop ends the request that's waiting.
                m_opening = false;
                char message[64];
                snprintf(message, sizeof(message), "the file didn't open: nothing came in %g s", stall);
                failLocked(0, m_url, "", message);
                m_fileStop = true;
                m_readStop = true;
                locker.unlock();
                log("gave up opening %s: nothing came in %g s, %u reads, %.2f MB in", urlForLog(m_url).c_str(), stall,
                    counts.requests - m_openCounts.requests, megabytes(bytes));
                locker.lock();
                continue;
            }
            if (at - m_openLoggedAt >= kOpenLogSeconds) {
                m_openLoggedAt = at;
                double since = at - m_openStart;
                unsigned reads = counts.requests - m_openCounts.requests;
                locker.unlock();
                log("opening, nothing played yet: %.0f s, %u reads done, %.2f MB in", since, reads, megabytes(bytes));
                locker.lock();
                continue;
            }
        }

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

        if (m_endTrace.due(now(), currentTimeLocked(), m_duration)) {
            double wall = now();
            char line[320];
            snprintf(line, sizeof(line),
                "end trace: media %.3f s, audio clock %.3f s, last picture %.3f s shown %.0f ms ago, %zu pictures ready, "
                "audio ring %.3f s, end of stream %s, %s, decode thread %s",
                currentTimeLocked(), m_clockTime + m_offset, m_shownThisSession ? m_shownTime + m_offset : -1.0,
                m_shownThisSession ? (wall - m_shownAt) * 1000 : -1.0, m_ready.size(),
                outputOpen && rate ? static_cast<double>(output->queued()) / rate : 0.0, m_ended ? "signalled" : "not yet",
                m_videoDone ? "video done" : "video going", m_phase.describe().c_str());
            locker.unlock();
            log("%s", line);
            locker.lock();
        }

        if (playing && now() - statsAt >= kStatsSeconds) {
            unsigned underruns = outputOpen ? output->underruns() : 0;
            char line[320];
            snprintf(line, sizeof(line),
                "%u pictures shown, %u dropped, %u left out to catch up, %u skips to a keyframe, %u stalls, %u gaps filled, "
                "%u underruns, %.1f s ahead, %zu pictures ready",
                m_shownCount, m_droppedCount, m_catchUpSkips, m_skips, m_stalls, m_gaps, underruns - underrunsSeen,
                m_demuxedEnd - m_clockTime, m_ready.size());
            if (!m_decoderDown && m_decoder && m_decoder->software()) {
                size_t length = strlen(line);
                snprintf(line + length, sizeof(line) - length, ", software video with %u B pictures left out", m_catchUpB);
            }
            m_shownCount = m_droppedCount = m_catchUpSkips = m_catchUpB = m_skips = m_stalls = m_gaps = 0;
            underrunsSeen = underruns;
            statsAt = now();
            char waits[128];
            bool haveWaits = waitCount.take(waits, sizeof(waits));
            locker.unlock();
            log("%s", line);
            if (haveWaits)
                log("audio: %s", waits);
            locker.lock();
            continue;
        }

        // Frames in hand the ring had no room for, or the size of the unit that comes next.
        size_t pending = 0;
        if (outputOpen && channels) {
            pending = restLeft() + (pcm.size() / channels - pcmDone);
            if (!pending && !m_audioUnits.empty())
                pending = pcm.size() / channels;
        }
        auto wait = AudioFeed::waitFor(playing, pending, pending ? output->space() : 0, rate, feedBackstop, PlayerTuning::kFeedBackstopIdle);
        bool timedOut = m_changed.wait_for(locker, std::chrono::milliseconds(wait.ms)) == std::cv_status::timeout;
        waitCount.ended(wait, timedOut);
    }
    locker.unlock();
    parkOrClose();
}

} // namespace Media
