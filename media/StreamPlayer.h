// An HLS stream played through the console's own hardware, for a page's window.wiiu.player and the
// screen's video box. HlsStream fetches it, a demuxer splits it (MPEG-TS or fragmented MP4,
// whichever comes), H264DEC decodes video into GX2 textures, and FFmpeg's AAC, AC-3 or E-AC-3
// decoder feeds AX, a voice to a channel up to 5.1, which AX folds to stereo with each voice's row.
//
// Audio is the clock. Each audio frame goes out at its own time: a gap between frames gets silence
// and an overlap gets trimmed, since some broadcasts drop audio frames and leave the holes in
// their timestamps. The screen shows the latest picture whose time has come, and before anything
// plays, the first one decoded. Video that falls a second behind the clock skips to its next
// keyframe.
//
// Each segment is demuxed whole before any of it queues, and all of it moves by one offset so it
// follows on from what's queued: at a discontinuity or where a stitched ad starts or ends, whenever
// its earliest sample, video or audio, is more than half a frame off, and otherwise when it's a
// second off, the way a live stream that fell behind its window comes back. An ad's times start
// over at 60 s whatever live's were, so a break plays straight through on one timeline. Where each
// ad and the return to live come on that timeline is kept, for the trace to say when playing gets
// there. A keyframe after one of those edges whose SPS isn't the one the decoder was set up with,
// or whose picture size differs, sets the decoder up again: the pictures it holds back come out
// first and show until the clock gets to the edge.
//
// The decoder comes through a HardwareH264 lease, taken at the first keyframe of a load and given
// back at the next load or unload. When the app gives up the foreground, the decoder ends before
// the release goes on and nothing decodes until it's back, when decoding starts again at the next
// keyframe. That comes through the lease, so the Backend's foreground calls do nothing here.
//
// Behind the Router it's the live backend, and a load with the Router's probe fetches the
// playlists again the way a plain load does. It plays live only: seek() does nothing, and the
// duration is infinite. VODs, EVENT playlists and files go to FfmpegBackend.
//
// Threads: the stream's own on core 0 fetches and demuxes, video decodes on core 2 and audio feeds
// AX from core 0, clear of the page's work on core 1. The page's calls come on the engine's thread
// and videoFrame() on the screen's. The screen has to stop asking for pictures before the player
// goes away.

#pragma once

#include "Backend.h"
#include "Cea608.h"
#include "DecodePhase.h"
#include "Demuxer.h"
#include "HardwareH264.h"
#include "HlsStream.h"
#include "Picker.h"
#include "Screen.h"
#include "Thread.h"
#include "ThreadWatch.h"
#include "PlayerHealth.h"
#include "BiscottiPlayer.h"

#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <string>

namespace Media {

class CurlFetcher;

class StreamPlayer final : public Backend,
                           private HlsStream::Client,
                           private HardwareH264::Holder {
public:
    struct Options {
        // PEM roots for HTTPS.
        std::string caFile;
        std::string userAgent;
        // The tallest variant the player picks when the page leaves the choice to it.
        uint32_t maxHeight { 720 };
        // The pixels a second the decoder keeps up with, about 9 ns a pixel on the console: 720p60
        // at 8.4 ms a frame and Twitch's 1080p60 source at 17.8 ms. A variant past it stays out of
        // the qualities the page can pick, so 1080p60's 124 million a second is out and 1080p30's
        // 62 million in. One that doesn't give its frame rate counts as 60. 0 for no limit.
        double maxPixelRate { 70e6 };
        // The most bits a second each of the player's requests takes in, for trying a slow
        // connection, or 0 for no limit. PLAYER_RATE_LIMIT overrides it.
        double rateLimit { 0 };
        // Where the player's log lines go, from any of its threads. The system log without one.
        std::function<void(const std::string&)> log;
        // A file to write the first units the video decoder gets to, for playertest to replay.
        // Empty for none.
        std::string dumpPath;
        // For test runs: log each fetch, each stall and each gap over 50 ms between the screen's
        // calls for a picture, and every 10 s the heap. PLAYER_TRACE=1 in the environment turns it
        // on as well.
        bool trace { false };
        // With trace on, also sample every 10 ms how the player's threads and the page's spend the
        // time (ThreadWatch). PLAYER_THREAD_WATCH=1 turns it on as well.
        bool threadWatch { false };
        // With trace on, also give each core's busy percent every 10 s, from a counting thread at
        // the lowest priority on each core (CoreLoad.h). PLAYER_CPU_METER=1 turns it on as well.
        bool cpuMeter { false };
        // The receive buffer each of the player's sockets asks for, set up the way SocketSetupWiiU.h
        // says: below 0 for its default, 0 to leave the system's 8 KB. PLAYER_RECEIVE_BUFFER
        // overrides it.
        int receiveBuffer { -1 };
        // The stream thread's priority on the console, lower first. Below 0 takes the placement
        // table's STREAM row, 18 unless THREAD_PRIORITY_STREAM or PLAYER_STREAM_PRIORITY says.
        int streamPriority { -1 };
        // The core the audio feed thread starts on, 0 to 2. Below 0 takes the placement table's
        // AUDIO row, 0 unless THREAD_CORE_AUDIO or PLAYER_AUDIO_CORE says.
        int audioCore { -1 };
        // What the player fetches through in place of curl, for playertest's replays, or null. It
        // has to outlive the player. caFile, userAgent, rateLimit and receiveBuffer are curl's.
        Fetcher* fetcher { nullptr };
        // Whether a keyframe past an edge with an SPS of its own sets the decoder up again even when
        // its picture size is the same. PLAYER_SPS_RESTART=0 turns it off, for trying whether
        // H264DEC takes a new profile and reorder count in the middle of a stream.
        bool spsRestart { true };
        // Whether a stall at a live stream's edge waits to play again for the media a fresh start
        // holds, three segments, or for as long as those last, rather than the second any other
        // start waits for. At the edge segments come as fast as they play, so a second ahead
        // stalls again at the next late one. PLAYER_EDGE_CUSHION=0 turns it off.
        bool edgeCushion { true };
        // How long a live stream keeps polling while nothing answers, before it fails. 0 fails
        // after three polls and the master. PLAYER_LIVE_RECONNECT=<seconds>.
        double liveReconnect { 60 };
        // How many segments back a live stream starts, 0 for two when the last stream's segments
        // came at twice the variant's bandwidth or more, else three. PLAYER_LIVE_START=<n>.
        int liveStart { 0 };
        // Seconds the decode thread waits for a texture with no call from the screen before it
        // gives the decoder back and the load fails, 0 for no limit. PLAYER_TEXTURE_WAIT sets it.
        double textureWait { 15 };
    };

    explicit StreamPlayer(Options);
    ~StreamPlayer();

    StreamPlayer(const StreamPlayer&) = delete;
    StreamPlayer& operator=(const StreamPlayer&) = delete;

    void load(const std::string& url, double startTime) override;
    void unload() override;
    void play() override;
    void pause() override;
    void seek(double seconds) override;
    bool setQuality(int index) override;
    void setVolume(double) override;
    void setMuted(bool) override;
    void setAudioTap(std::shared_ptr<AudioTap>) override;
    Status status() override;
    Media::Status mediaStatus() override;
    // Live HLS and a pick of the variants.
    Features features() override { return { true, false, false, true, true, m_captionsOn }; }
    // CC1 once the stream has carried any 608.
    std::vector<TextTrack> textTracks() override;
    std::vector<TextCue> takeTextCues() override;

    bool videoFrame(Present::VideoFrame&) override;

private:
    struct VideoUnit {
        double time { 0 };
        double duration { 0 };
        bool keyframe { false };
        // A picture later ones may be predicted from, nal_ref_idc not 0.
        bool reference { true };
        // From a stitched ad's segment.
        bool ad { false };
        // The first unit of a segment past an edge: a discontinuity, or ad to live or back.
        bool edge { false };
        // A keyframe's picture size and last SPS.
        uint32_t width { 0 };
        uint32_t height { 0 };
        std::vector<uint8_t> sps;
        std::vector<uint8_t> data;
    };

    struct AudioUnit {
        double time { 0 };
        double duration { 0 };
        bool ad { false };
        std::vector<uint8_t> data;
        // The first frame of a session, and the first after the codec or its config changes, opens
        // a decoder for the codec with the config: AAC's AudioSpecificConfig, or nothing for AC-3
        // and E-AC-3, whose frames each carry their own.
        bool opensDecoder { false };
        AudioCodec codec {};
        std::vector<uint8_t> config;
    };

    // Where an ad or the return to live starts, in the stream's seconds after the move.
    struct Mark {
        double time { 0 };
        bool ad { false };
        Hls::AdCue cue;
        // Playing got there, and the screen put up a picture from past it.
        bool heard { false };
        bool seen { false };
    };

    struct Picture {
        int texture { -1 };
        double time { 0 };
    };

    void variants(const std::vector<Hls::Variant>&) override;
    void filtered(const std::string&) override;
    void listed(const std::string&) override;
    void chose(const Hls::Variant&, const std::string&) override;
    void playlist(bool live, double duration) override;
    bool chunk(const HlsStream::Chunk&) override;
    double ahead() override;
    uint64_t aheadBytes() override;
    void failed(int status, const std::string& url, const std::string& body, const std::string& message) override;
    void ended() override;
    void fetched(HlsStream::Fetch, uint64_t sequence, const Response&) override;
    void retrying(HlsStream::Fetch, int failed, double wait, double ahead, bool linkBack) override;
    void picked(const Hls::Variant&, double throughput) override;
    void gap(uint64_t sequence, double duration, bool alternate) override;
    void reconnecting(bool on, double seconds) override;
    void liveStarted(int segments, const std::string& why) override;

    // On ProcUI's thread, from HardwareH264. stopDecoding() and decodeState() take no lock, so a
    // release never waits on one of this player's threads.
    void stopDecoding() override;
    void setUpAgain() override;
    std::string decodeState() override;

    void stopStream();
    void restart(const std::string& url, double seconds, int variant);
    void newSessionLocked(double startTime);
    void resetLoadLocked();
    void takeSample(Sample&&);
    void queueSegment(const HlsStream::Chunk&, bool edge);
    void markLocked(double clock);
    double clockLocked() const;
    double currentTimeLocked() const;
    void failLocked(int status, const std::string& url, const std::string& body, const std::string& message);
    void log(const char* format, ...) __attribute__((format(printf, 2, 3)));
    void trace(const char* format, ...) __attribute__((format(printf, 2, 3)));
    void traceLoop();

    void decodeLoop();
    // 1 set up, 0 not now for want of the foreground, -1 failed.
    int openDecoder(std::unique_lock<std::mutex>&, uint32_t width, uint32_t height);
    void closeDecoder(std::unique_lock<std::mutex>&);
    // The matrix and range an SPS says, for the pictures after it. Under m_lock.
    void takeLookLocked(const std::vector<uint8_t>& sps);
    void giveBackDecoder(std::unique_lock<std::mutex>&);
    void collectPictures();
    bool dumpUnit(FILE*&, const VideoUnit&);
    void audioLoop();

    Options m_options;
    std::unique_ptr<CurlFetcher> m_fetcher;
    std::unique_ptr<HlsStream> m_stream;
    // With trace on.
    std::unique_ptr<ThreadWatch> m_watch;
    // What the decode thread is doing, set by it alone and read by a release that gave up, and
    // when the last release told it to stop.
    DecodePhase m_phase;
    std::atomic<uint32_t> m_releasedAt { 0 };
    // The last segment's fetch, for the line that says how it demuxed. On the stream's thread.
    std::string m_fetchLine;

    // Demuxing, on the stream's thread, and reset with it stopped.
    std::unique_ptr<Demuxer> m_demuxer;
    bool m_transportStream { false };
    bool m_packedAudio { false };
    // What the demuxers noted, each logged once.
    std::set<std::string> m_notes;
    // The last fMP4 init, for a new demuxer at a discontinuity that brings none, and whether the
    // demuxer has just had it.
    std::vector<uint8_t> m_init;
    bool m_initFresh { false };
    bool m_timelineStarted { false };
    // Added to the stream's times, to move a segment that jumped back in line.
    double m_shift { 0 };
    std::vector<uint8_t> m_lastConfig;
    AudioCodec m_lastCodec {};
    bool m_lastSet { false };
    // The segment being demuxed, in its own times, until it's all out.
    std::vector<VideoUnit> m_segmentVideo;
    std::vector<AudioUnit> m_segmentAudio;
    bool m_segmentAd { false };
    // Whether the last segment queued was an ad's.
    bool m_lastAd { false };
    uint32_t m_audioRate { 0 };
    uint32_t m_audioChannels { 0 };

    // Everything below here is under m_lock, except where it says otherwise. Nothing that can take
    // long runs under it, since the screen's thread takes it every frame.
    std::mutex m_lock;
    std::condition_variable m_changed;
    bool m_quit { false };
    // Bumped whenever what's queued stops counting: a load, a restart or an unload.
    unsigned m_session { 0 };
    // Bumped by each load and unload, which give the decoder up.
    unsigned m_load { 0 };

    std::string m_url;
    State m_state { State::Idle };
    bool m_paused { true };
    std::vector<Hls::Variant> m_variants;
    int m_quality { -1 };
    bool m_autoQuality { true };
    double m_volume { 1 };
    bool m_muted { false };
    std::shared_ptr<AudioTap> m_tap;
    Error m_error;
    // The stream has handed over its last segment.
    bool m_ended { false };

    // The time playing starts from, which the stream's time goes on from, and what gets added to a
    // time in the stream to make it the page's, once the first segment has said.
    double m_startTime { 0 };
    double m_offset { 0 };
    bool m_offsetKnown { false };

    // Media demuxed and waiting for the decoders, in the stream's seconds.
    // The byte cap on what the stream reads ahead, PLAYER_READAHEAD_MB, 0 for none, and when its
    // line last went out.
    uint64_t m_aheadCap { 0 };
    double m_aheadCapLogged { -1 };
    std::deque<VideoUnit> m_videoUnits;
    std::deque<AudioUnit> m_audioUnits;
    bool m_hasVideo { false };
    bool m_hasAudio { false };
    // The video's 608 captions on the player's timeline, fed from the stream's thread as each
    // segment queues. PLAYER_CAPTIONS=0 leaves them unread.
    bool m_captionsOn { true };
    Cea608::Track m_captions;
    bool m_captionsLogged { false };
    // mediaStatus()'s, for the load rather than the session. Every seek lands at once.
    bool m_sawVideo { false };
    bool m_sawAudio { false };
    bool m_presenting { false };
    unsigned m_seeks { 0 };
    double m_firstTime { -1 };
    double m_demuxedEnd { -1 };
    double m_videoEnd { -1 };
    double m_audioEnd { -1 };
    // The ads and returns to live ahead of playing, and the last one it got to.
    std::deque<Mark> m_marks;
    bool m_adPlaying { false };
    // A live stream's polls stopped answering and it keeps trying, since then.
    bool m_reconnecting { false };
    double m_reconnectStart { 0 };
    // The ad playing, and where it started in the stream's seconds.
    Hls::AdCue m_adCue;
    double m_adTime { 0 };
    // Silence put in the audio's holes since the break started.
    unsigned m_adHoles { 0 };

    // The clock, in the stream's seconds, as the audio thread last read it, and when.
    double m_clockTime { 0 };
    double m_clockStamp { 0 };
    bool m_clockRunning { false };
    bool m_clockValid { false };
    // Which picture each of the screen's calls puts up.
    Picker m_picker;

    // Each texture is free, in the decoder, ready or shown. Free ones get used oldest first, since
    // the decoder can still read a picture it put out as a reference for the ones after it.
    std::deque<int> m_freeTextures;
    std::deque<Picture> m_ready;
    int m_shown { -1 };
    // The session each texture was decoded for, on the decode thread.
    std::vector<unsigned> m_textureSession;
    uint32_t m_pictureWidth { 0 };
    uint32_t m_pictureHeight { 0 };
    // The matrix and range the decoder's SPS says, for its pictures.
    Present::ColorMatrix m_pictureMatrix { Present::ColorMatrix::Bt709 };
    bool m_pictureFull { false };
    // No decoder, or one on its way down or up: the screen gets no picture meanwhile, and each of
    // its calls counts, so the decode thread can tell when the screen is done with a texture.
    bool m_decoderDown { true };
    // The lease, while a load has one. Only the decode thread changes it, under m_lock.
    std::unique_ptr<HardwareH264::Lease> m_lease;
    // Whether the lease lets the decoder be called. A release clears it without m_lock, so a
    // wait that misses the wake sees it at its next turn.
    std::atomic<bool> m_decoderAllowed { true };
    // setUpAgain() calls, under m_lock, so a setup can tell an acquire came while it ran.
    unsigned m_setUpAgains { 0 };
    unsigned m_screenCalls { 0 };

    // For the log.
    unsigned m_shownCount { 0 };
    unsigned m_droppedCount { 0 };
    // Each shown picture's distance from the clock since the last report, in seconds, while the
    // clock runs.
    unsigned m_offsets { 0 };
    double m_offsetTotal { 0 };
    double m_offsetWorst { 0 };
    // Every dropped picture, for the paint workers' breaker.
    unsigned m_droppedTotal { 0 };
    // mediaStatus()'s counts for the load, under the lock.
    unsigned m_framesShown { 0 };
    unsigned m_framesDropped { 0 };
    HealthPublisher m_health;
    unsigned m_skips { 0 };
    unsigned m_stalls { 0 };
    unsigned m_gaps { 0 };
    // Pictures come out late, so the decode thread leaves the next unit nothing refers to out.
    // PLAYER_CATCH_UP=0 turns it off.
    bool m_catchUp { true };
    bool m_catchUpArmed { false };
    unsigned m_catchUpSkips { 0 };
    // When the stall started, 0 when there's none, and the media ahead one at the live edge waits
    // for, 0 for kStartAhead.
    double m_stallStart { 0 };
    double m_resumeAhead { 0 };
    // For the trace: when the last segment came, and the screen's calls.
    double m_lastChunkAt { 0 };
    bool m_screenWatched { false };
    double m_lastScreenCall { 0 };
    unsigned m_screenGaps { 0 };
    double m_longestScreenGap { 0 };

    Thread m_decodeThread;
    Thread m_audioThread;

    // Trace lines waiting for the trace thread, which writes them to the log so no other thread
    // waits on the app's log, with when the player started, the time each line gives.
    std::mutex m_traceLock;
    std::condition_variable m_traceChanged;
    // Under m_traceLock.
    std::deque<std::string> m_traceQueue;
    unsigned m_traceDropped { 0 };
    bool m_traceQuit { false };
    double m_traceStart { 0 };
    Thread m_traceThread;
};

} // namespace Media
