// The Router's backend for everything that isn't live, and for live too when it plays the sound
// alone: an HLS playlist that has ended (a VOD), one
// still growing (EVENT, the VOD of a broadcast still going), and files such as a clip's MP4, read
// through HTTP Range requests. HlsStream follows a playlist and VodReader demuxes, FFmpeg's mov for
// fragmented MP4 and files and TsDemuxer for MPEG-TS. Video goes through a VideoDecoder: H.264 to
// the console's decoder through a HardwareH264 lease, taken at the first picture of a load and given
// back at the next load or unload, and other codecs to a SoftwareVideo, set up the same way. Audio
// goes through AudioDecoder into AudioOutput.
//
// Audio is the clock: the frames AX has played, plus where the session started. With no audio it's
// the system's clock. A gap in the audio's times gets silence, since some broadcasts drop AAC
// frames and leave the holes, so the clock stays with the pictures. Position is the clock clamped
// to the duration, which is the sum of the playlist's segments or the file's header.
//
// A master whose variant takes its audio from a rendition of its own has that rendition's segments
// demuxed beside the variant's, by a reader of their own, and the variant's own audio, if any, left
// out. Renditions keep the same timestamps for the same media, so the audio's segments move by the
// shift the variant's segment with the same discontinuity sequence got, and a stretch the video
// hasn't reached yet goes on from the audio's own end. The audio stays the clock.
//
// A seek starts the stream over at the segment holding the time, or moves the file to the keyframe
// at or before it, with everything queued thrown away. Decoding starts at that keyframe, pictures
// from before the time never go up and audio from before it gets cut. A quality pick starts over
// the same way, and play() after the end starts over from 0. A seek ahead to a time already
// demuxed, with a keyframe queued at or before it, keeps the source going and drops what's queued
// before that keyframe instead (PLAYER_SEEK_QUEUED=0 turns it off). A file's thread stays up across
// seeks: a seek stops the read it's waiting on and the thread moves to the newest time, so a burst
// of seeks costs one move and an open in progress isn't thrown away (PLAYER_SEEK_RETARGET=0 stops
// and starts the thread for each one instead).
//
// setRate() plays at the page's playbackRate, 0.5 to 2, capped by the most the media plays at.
// Live plays every rate at 1. For a video the cap comes from maxPixelRate and the video's size and
// frame rate, and goes lower when the decoder falls behind at the rate (DecodeCap). The audio is
// resampled, so the pitch moves with the rate, and it stays the clock, which the pictures follow.
// PLAYER_RATE=0 plays every rate at 1.
//
// metadataOnly, for preload=metadata, stops the source once the first unit is in, and the first
// video unit too when there's video. play(), a seek or setMetadataOnly(false) lets it read on.
//
// When the app gives up the foreground, decoding stops and the decoder ends before the release
// goes on, and the audio pauses, which stops the clock. When it comes back, the units since the last
// keyframe decode again, so the picture that was up comes back with the audio where it stopped.
//
// A load of samples the page pushes through MSE is the third source. Nothing gets fetched: each
// sample becomes a unit the way VodReader makes one, times are the page's own, and WebCore keeps
// what's buffered and the duration. A track takes more while it has less than pushAhead seconds and
// pushBytes queued past the clock. seekTo() starts over the way a seek does, minus the fetch, and so
// does seek(). play() after the end leaves the seek back to the page. whenReadyForMore()'s callbacks
// run from status() and mediaStatus(), which the page polls.
//
// Threads: the stream's or the file's own on core 0 fetches and demuxes, video decodes on core 2 and
// audio feeds AX from core 0. While a software decoder plays, the engine's paint passes keep off
// core 2. The page's calls, SampleSink's included, come on the View's thread and
// videoFrame() on the screen's, which has to stop asking before the backend goes.

#pragma once

#include "Backend.h"
#include "Cea608.h"
#include "ClipRung.h"
#include "DecodePhase.h"
#include "EndTrace.h"
#include "Fetcher.h"
#include "HardwareH264.h"
#include "HlsStream.h"
#include "HlsSubtitles.h"
#include "Picker.h"
#include "PlaybackRate.h"
#include "PlayerHealth.h"
#include "RangeFetcher.h"
#include "Thread.h"
#include "ThreadWatch.h"
#include "VideoDecoder.h"
#include "VodReader.h"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>

namespace Media {

class LeaseVideo;
class PrimedFetcher;
class SoftwareCodec;
class SoftwareVideo;

class FfmpegBackend final : public Backend, private SampleSink, private HlsStream::Client, private HardwareH264::Holder {
public:
    struct Options {
        // PEM roots for HTTPS.
        std::string caFile;
        std::string userAgent;
        // A proxy URL for every request, or empty for libcurl's own choice, which follows
        // ALL_PROXY.
        std::string proxy;
        // The tallest variant the stream picks when the page leaves the choice to it.
        uint32_t maxHeight { 720 };
        // StreamPlayer's limit: a variant past this many pixels a second stays out of the
        // qualities, and one that doesn't give its frame rate counts as 60. 0 for no limit.
        double maxPixelRate { 70e6 };
        // A file whose video is over fileLimits, taller or faster than the decoder keeps up with,
        // fails when it opens, with one log line either way. Off unless set.
        bool limitFiles { false };
        ClipLimits fileLimits;
        // What a pushed track can have queued past the clock and still take more.
        double pushAhead { 10 };
        size_t pushBytes { 8 * 1024 * 1024 };
        // Plays the sound alone, for an <audio> element: video packets are skipped without being
        // decoded, so it never takes the decoder or shows a picture, and it reads as having no video.
        bool audioOnly { false };
        // A file that's opening fails once nothing has come in for this long, with the error a failed
        // request gets. 15 s is three of the fetcher's 5 s stall limits, the longest one read's tries
        // go with nothing coming before the reader gives up on its own. 0 waits as long as they do.
        double openStall { 15 };
        // Makes the software decoder for a video codec, or null for none, which leaves H.264 to the
        // console's decoder. Unset, H.264 goes to the console's decoder, or with PLAYER_FAKE_VIDEO=1
        // to FakeCodec, and nothing else has a decoder.
        std::function<std::unique_ptr<SoftwareCodec>(VideoCodec)> softwareCodec;
        // Where log lines go, from any of the backend's threads. The system log without one.
        std::function<void(const std::string&)> log;
        // The language an HLS audio rendition gets picked by when its group has no default, as a
        // BCP 47 tag, the console's own for an app that knows it. HLS_AUDIO_LANGUAGE overrides it.
        std::string audioLanguage;
        // Makes the fetcher a subtitle rendition's thread gets. The libcurl constructor makes one
        // like its own when it's unset; without one no subtitles get fetched.
        std::function<std::unique_ptr<Fetcher>()> subtitleFetcher;
    };

    // Fetches with libcurl.
    explicit FfmpegBackend(Options);
    // Fetches playlists and segments with fetcher and files with rangeFetcher.
    FfmpegBackend(Options, std::unique_ptr<Fetcher> fetcher, std::unique_ptr<RangeFetcher> rangeFetcher);
    ~FfmpegBackend();

    FfmpegBackend(const FfmpegBackend&) = delete;
    FfmpegBackend& operator=(const FfmpegBackend&) = delete;

    // A URL whose path ends in .m3u8 is HLS, anything else a file.
    void load(const std::string& url, double startTime) override;
    // The probe's master and media playlist answer the stream's first requests for them. A finished
    // playlist, and the master, keep answering for the seeks after.
    void loadProbed(const std::string& url, double startTime, const Probe&) override;
    SampleSink* loadSamples(const std::string& url) override;
    void unload() override;
    void setMetadataOnly(bool) override;
    void play() override;
    void pause() override;
    void seek(double seconds) override;
    bool setQuality(int index) override;
    void setVolume(double) override;
    void setMuted(bool) override;
    void setRate(double) override;
    void setAudioTap(std::shared_ptr<AudioTap>) override;
    Status status() override;
    Media::Status mediaStatus() override;

    bool videoFrame(Present::VideoFrame&) override;

    // The audio pauses without the foreground. The decoder hears about it from HardwareH264.
    void foregroundReleased() override;
    void foregroundAcquired() override;

    // Range requests made for the file loaded, for the checks.
    unsigned fileRequests();

    // The HLS audio renditions of the playing variant's group and the one that plays, for an
    // audioTracks list. Empty with no AUDIO group.
    HlsStream::AudioTracks audioTracks();
    // Every EXT-X-MEDIA the master listed, subtitles and closed captions too.
    std::vector<Hls::Rendition> renditions();
    // CC1 as track 0 once the video has carried 608, then the master's SUBTITLES renditions with a
    // URI, in its order, for the group the variants name, from 1. The one shown gets followed.
    std::vector<TextTrack> textTracks() override;
    std::vector<TextCue> takeTextCues() override;
    void showTextTrack(int) override;
    // index is into audioTracks()'s renditions, -1 for the stream's own pick. The stream starts
    // over where it is, the way a quality pick does.
    void setAudioTrack(int index);
    // audioTracks() as the Backend's audio tracks, ids being indexes into its renditions, for a
    // player's audio list. One track or none lists nothing, since there's nothing to pick.
    std::vector<TrackInfo> tracks() override;
    void selectTrack(TrackType, int id) override;

    // What the screen got, for vodtest's lines: pictures that went up, ones passed over, and calls
    // that kept the one already up while the clock ran, how far each new picture's time was from
    // the clock then, in seconds, and the audio's underruns. Pictures that came after a later one
    // had gone up and never went up themselves, the screen calls each picture stayed up for while
    // the clock ran, and the units left out of the decoder to catch up. takeCounts() hands them
    // over and starts them from 0.
    struct Counts {
        unsigned shown { 0 };
        unsigned dropped { 0 };
        unsigned repeated { 0 };
        unsigned offsets { 0 };
        double offsetTotal { 0 };
        double offsetWorst { 0 };
        unsigned underruns { 0 };
        unsigned outOfOrder { 0 };
        unsigned stays { 0 };
        unsigned stayTotal { 0 };
        unsigned stayWorst { 0 };
        unsigned catchUpSkips { 0 };
        // The ones of those the decoder knew were B pictures.
        unsigned catchUpB { 0 };
        // The clock is moving: the audio's, or the system's with no audio.
        bool clockRunning { false };
    };
    Counts takeCounts();

private:
    struct Picture {
        int texture { -1 };
        double time { 0 };
    };

    void start(const std::string& url, double startTime, const Probe*);
    bool startSource(const std::string& url, double seconds, int variant);
    void stopSource();
    void seekFrom(double seconds, bool counted);
    void restart(double seconds, int variant, bool counted = false);
    // A seek the queue already holds, or a file's or a playlist's thread moved without a restart.
    // Each says whether it took the seek. A playlist's can go onto variant, an index or -1 for the
    // stream's pick, and audioAgain takes the audio rendition asked for last.
    bool skipInQueueLocked(double seconds, bool counted, std::string& note);
    bool retargetLocked(double seconds, bool counted);
    bool seekStreamLocked(double seconds, bool counted, int variant = HlsStream::kKeepVariant, bool audioAgain = false);
    // On the file's thread: takes the newest seek's time, if one came.
    bool takeRetargetLocked(double& seconds);
    // The source has what metadataOnly asks for, so it reads nothing more.
    bool heldLocked() const;
    // Bytes of units not yet decoded, ReadAhead.h's count.
    uint64_t heldBytesLocked() const;
    // Whether the fetch waits for the byte cap with ahead seconds held, and when it starts to, a
    // "read-ahead held" line for logReadAhead() at most every kReadAheadLogGap seconds.
    bool aheadCappedLocked(double ahead, std::string& note);
    void logReadAhead(const std::string& note);
    void seekAskedLocked(double seconds, bool counted);
    void resetLoadLocked();
    void newSessionLocked(double startTime);
    void takeUnit(VodReader::Unit&&);
    // A unit from the audio rendition's reader.
    void takeRenditionUnit(VodReader::Unit&&);
    void queueUnitLocked(VodReader::Unit&&);
    void fileLoop(std::string url, double seconds);
    double clockLocked() const;
    // The most this load plays at, and the rate that plays from the page's, with a log line when
    // either changes.
    double maxRateLocked() const;
    void updateRateLocked(std::string& line);
    double currentTimeLocked() const;
    Status statusLocked() const;
    void failLocked(int status, const std::string& url, const std::string& body, const std::string& message);
    // Starts following the subtitle rendition m_textTrack names, at its playlist's URL.
    void followSubtitles(const std::string& url);
    void log(const char* format, ...) __attribute__((format(printf, 2, 3)));
    void logNotes(VodReader&);

    void variants(const std::vector<Hls::Variant>&) override;
    void playlist(bool live, double duration) override;
    bool chunk(const HlsStream::Chunk&) override;
    double ahead() override;
    uint64_t aheadBytes() override;
    void failed(int status, const std::string& url, const std::string& body, const std::string& message) override;
    void ended() override;
    void picked(const Hls::Variant&, double throughput) override;
    void audioChanged(const HlsStream::AudioTracks&) override;
    void retrying(HlsStream::Fetch, int failed, double wait, double ahead, bool linkBack) override;
    void seeked(double startTime, uint64_t sequence, double segmentStart, bool cut, const Hls::Variant* variant,
        bool fetched) override;

    // On ProcUI's thread, from HardwareH264. stopDecoding() and decodeState() take no lock, so a
    // release never waits on one of this backend's threads.
    void stopDecoding() override;
    void setUpAgain() override;
    std::string decodeState() override;

    struct PushedTrack {
        Track track;
        // Where what's queued ends, in the page's seconds, -1 with nothing queued.
        double end { -1 };
        bool ended { false };
    };

    void configure(const Track&) override;
    void enqueue(uint32_t trackId, const Sample&, uint32_t timescale) override;
    void flush(uint32_t trackId) override;
    bool readyForMore(uint32_t trackId) override;
    void whenReadyForMore(uint32_t trackId, std::function<void()>) override;
    void endOfTrack(uint32_t trackId) override;
    void seekTo(double seconds) override;
    void setDuration(double seconds) override;
    PushedTrack* pushedTrack(uint32_t trackId);
    void clearPushed();
    void pushedKindsLocked();
    bool readyLocked(uint32_t trackId);
    void runReadyCallbacks();

    void decodeLoop();
    // 1 when the decoder is set up, 0 when it has to wait for the foreground, kDecoderNotForThis
    // when no decoder takes the picture, kDecoderKept when another player holds the hardware one.
    static constexpr int kDecoderNotForThis = -1;
    static constexpr int kDecoderKept = -2;
    int openDecoder(std::unique_lock<std::mutex>&, VideoCodec, uint32_t width, uint32_t height);
    // The picture can't decode and the load has sound: the video track goes, mediaStatus() says
    // there's no video, so the controls show the speaker picture, and the sound plays on.
    // PLAYER_SOUND_ONLY_FALLBACK=0 fails the load instead.
    static bool soundOnlyFallback();
    // Gapless between audio-only files (AudioHandoff): on unless PLAYER_GAPLESS=0.
    static bool gapless();
    void dropVideoLocked(std::unique_lock<std::mutex>&, VideoCodec, uint32_t width, uint32_t height);
    // A picture the hardware decoder turned down on a stream that can move and has a variant with
    // fewer pixels: the stream leaves that many pixels and more out of its picks for this URL and
    // goes on from the clock in the variant it picks, so the picture stays. False otherwise.
    bool stepDownLocked(std::unique_lock<std::mutex>&, uint32_t width, uint32_t height);
    std::unique_ptr<SoftwareCodec> softwareCodecFor(VideoCodec);
    // Every slot free and nothing up, for a decoder just set up.
    void startPictures(uint32_t width, uint32_t height);
    void closeDecoder(std::unique_lock<std::mutex>&);
    // For a jump to the next keyframe: what the decoder holds back goes, and its slots come free.
    void resetDecoderLocked();
    void giveBackDecoder(std::unique_lock<std::mutex>&);
    void collectPictures();
    // Pictures before this time were only decoded for the ones after them and never go up.
    double firstShownLocked() const;
    // How many of the ready pictures the screen may pick from: the ones no unit still to come out
    // of the decoder can go ahead of, or all of them when no texture is free.
    size_t inOrderLocked() const;
    void audioLoop();

    Options m_options;
    std::unique_ptr<Fetcher> m_fetcher;
    std::unique_ptr<RangeFetcher> m_rangeFetcher;
    std::unique_ptr<PrimedFetcher> m_primed;
    std::unique_ptr<HlsStream> m_stream;

    // Demuxing, on the stream's or the file's thread, and changed only with both stopped. A file's
    // reader stays open from one seek to the next.
    std::unique_ptr<VodReader> m_reader;
    double m_chunkStart { 0 };
    bool m_chunkFirst { false };
    bool m_timelineStarted { false };
    // Added to the stream's times, to move a segment that jumped back in line.
    double m_shift { 0 };
    // What the readers' demuxers noted, each logged once. On whichever thread reads.
    std::set<std::string> m_notes;
    // The audio rendition's reader and its own chunk state, whether it plays rather than the
    // variant's own audio, the end of the variant's units, and the shift each discontinuity
    // sequence's first variant segment got.
    std::unique_ptr<VodReader> m_renditionReader;
    bool m_separate { false };
    double m_renditionStart { 0 };
    bool m_renditionFirst { false };
    uint64_t m_renditionSequence { 0 };
    double m_renditionShift { 0 };
    double m_renditionEnd { -1 };
    uint64_t m_chunkSequence { 0 };
    // The seek number of the chunks being read, only the stream's thread's, and the newest one
    // HlsStream::seek() gave, under m_lock. Chunks and units for an older one are dropped.
    unsigned m_chunkSeek { 0 };
    unsigned m_streamSeek { 0 };
    double m_variantEnd { -1 };
    std::map<uint64_t, double> m_shifts;
    // HLS_ALT_AUDIO=0 and HLS_AES128=0.
    bool m_separateOn { true };
    bool m_aesOn { true };
    Thread m_fileThread;
    std::atomic<bool> m_fileStop { false };
    // What the reader's fetches watch: set by stopSource() and by a seek that moves the file's
    // thread, which clears it once it has the new time.
    std::atomic<bool> m_readStop { false };
    std::atomic<unsigned> m_fileRequests { 0 };
    // A file's audio tracks as audioTracks() answers, the one playing, and the one setAudioTrack()
    // asked for that the file's thread hasn't taken yet, -1 for none. Under m_lock.
    std::vector<Hls::Rendition> m_fileAudio;
    int m_fileAudioChosen { -1 };
    int m_fileAudioWanted { -1 };
    // What a file needs ahead before it plays, PLAYER_FILE_START_AHEAD, and again after a stall,
    // which grows with each stall in the load up to kFileStartMost.
    double m_fileStartAhead { 2 };
    // The byte cap on what the stream or the file reads ahead, PLAYER_READAHEAD_MB, 0 for none.
    uint64_t m_aheadCap { 0 };
    double m_aheadCapLogged { -1 };

    // The pushed source, on the View's thread.
    bool m_pushed { false };
    std::vector<PushedTrack> m_pushedTracks;
    VodReader::Configs m_pushedConfigs;
    std::vector<std::pair<uint32_t, std::function<void()>>> m_readyCallbacks;

    // Everything below here is under m_lock, except where it says otherwise. Nothing that can take
    // long runs under it, since the screen's thread takes it every frame.
    std::mutex m_lock;
    std::condition_variable m_changed;
    bool m_quit { false };
    // Set in the constructor when the decode or audio thread didn't start; every load fails then.
    bool m_workersDown { false };
    // Bumped whenever what's queued stops counting: a load, a seek or an unload.
    unsigned m_session { 0 };
    // Bumped by each load and unload, which give the decoder back.
    unsigned m_load { 0 };
    // A file being opened, for the log and its deadline: when the open started, the range fetcher's
    // counts then, the bytes in when last looked at and when that last grew, and the last log line.
    bool m_opening { false };
    double m_openStart { 0 };
    RangeFetcher::Counts m_openCounts;
    int64_t m_openBytes { 0 };
    double m_openProgressAt { 0 };
    double m_openLoggedAt { 0 };
    // Bumped when the page drops the video queued, so decoding starts again at a keyframe.
    unsigned m_videoFlushes { 0 };
    // The file's thread is up and reading, the session it reads for, which a unit from an older one
    // is dropped against, and a seek it hasn't taken yet, whose time is m_startTime.
    bool m_fileRunning { false };
    unsigned m_readSession { 0 };
    bool m_fileRetarget { false };
    // PLAYER_SEEK_QUEUED=0 and PLAYER_SEEK_RETARGET=0.
    bool m_seekQueuedOn { true };
    // How long before its sound runs out an audio-only file ends for gapless, PLAYER_GAPLESS_LEAD_MS.
    double m_gaplessLead { 2.0 };
    // The shortest file that ends early, PLAYER_GAPLESS_SHORTEST in seconds, so a sound effect
    // played again from 0 starts over rather than waiting behind its own tail.
    double m_gaplessShortest { 10.0 };
    bool m_seekRetargetOn { true };
    // HLS_SEEK_RESTART=1 (or PLAYER_SEEK_STREAM=0): an HLS VOD seek past the queue, a quality or
    // audio track picked partway and a seek after the end restart the stream's thread.
    bool m_seekStreamOn { true };
    // The page's seek being timed for the log: when it came, where to, how it went, and how many
    // seeks came after it before it landed.
    double m_seekAskedAt { -1 };
    double m_seekTarget { 0 };
    const char* m_seekHow { "" };
    unsigned m_seekReplaced { 0 };
    // The last audio unit the audio thread took that opened its decoder, for a seek within the
    // queue to open the next decoder the same way.
    struct AudioOpener {
        bool set { false };
        AudioCodec codec {};
        std::vector<uint8_t> config;
        uint32_t sampleRate { 0 };
        uint32_t channels { 0 };
    };
    AudioOpener m_audioOpener;
    // preload=metadata, whether the source stopped for it and that's been logged.
    bool m_metadataOnly { false };
    bool m_heldLogged { false };

    std::string m_url;
    bool m_file { false };
    State m_state { State::Idle };
    bool m_paused { true };
    bool m_live { false };
    // 608 in the video, fed as units queue, and the subtitle rendition followed.
    // PLAYER_CAPTIONS=0 and HLS_SUBTITLES=0 turn each off.
    bool m_captionsOn { true };
    bool m_subtitlesOn { true };
    mutable Cea608::Track m_captions;
    bool m_captionsLogged { false };
    std::vector<TextCue> m_subtitleCues;
    // On the page's thread only.
    int m_textTrack { -1 };
    std::unique_ptr<HlsSubtitles> m_subtitles;
    double m_duration { 0 };
    std::vector<Hls::Variant> m_variants;
    int m_quality { -1 };
    bool m_autoQuality { true };
    double m_volume { 1 };
    bool m_muted { false };
    // The page's playbackRate, the rate that plays, and the cap and rate last logged. PLAYER_RATE=0
    // turns rates other than 1 off.
    double m_askedRate { 1 };
    double m_playRate { 1 };
    double m_loggedCap { 0 };
    double m_loggedRate { 1 };
    bool m_rateOn { true };
    // The video's frame rate from its first units and what the decoder keeps up with, both for
    // the load.
    FrameRate m_frameRate;
    DecodeCap m_decodeCap;
    std::shared_ptr<AudioTap> m_tap;
    Error m_error;
    // The stream or the file has handed over its last unit, and the decoder has put out its last
    // picture.
    bool m_ended { false };
    bool m_videoDone { false };

    // Where playing starts, in the playlist's or the file's seconds, and what gets added to a time
    // in the stream to make it one of those, once the first unit has said.
    double m_startTime { 0 };
    double m_offset { 0 };
    bool m_offsetKnown { false };
    // Pictures from before this, in the stream's seconds, never go up.
    double m_dropBefore { 0 };

    // Media demuxed and waiting for the decoders, in the stream's seconds.
    std::deque<VodReader::Unit> m_videoUnits;
    std::deque<VodReader::Unit> m_audioUnits;
    bool m_hasVideo { false };
    bool m_hasAudio { false };
    // mediaStatus()'s, for the load rather than the session.
    bool m_sawVideo { false };
    // The picture couldn't decode, so the load plays its sound alone and leaves its video units out.
    bool m_videoDropped { false };
    bool m_sawAudio { false };
    bool m_presenting { false };
    unsigned m_seeksAsked { 0 };
    unsigned m_seeksLanded { 0 };
    double m_firstTime { -1 };
    // Where the source's units start since it last started over, in the stream's seconds, which a
    // seek within the queue keeps. buffered runs from here.
    double m_bufferedFrom { -1 };
    bool m_videoQueued { false };
    double m_demuxedEnd { -1 };
    double m_audioEnd { -1 };

    // The clock, in the stream's seconds, as the audio thread last read it, and when.
    double m_clockTime { 0 };
    double m_clockStamp { 0 };
    // The rate the clock moves at from m_clockTime, which the audio already queued keeps.
    double m_clockRate { 1 };
    bool m_clockRunning { false };
    bool m_clockValid { false };
    Picker m_picker;

    // The decoder while this load has it. Set and cleared on the decode thread, read on the
    // screen's. m_decoder is m_hardware, over the lease, or m_software, and m_codec what it decodes.
    std::unique_ptr<HardwareH264::Lease> m_lease;
    std::unique_ptr<LeaseVideo> m_hardware;
    std::unique_ptr<SoftwareVideo> m_software;
    VideoDecoder* m_decoder { nullptr };
    VideoCodec m_codec {};
    // PLAYER_FAKE_VIDEO=1: H.264 goes to FakeCodec.
    bool m_fakeVideo { false };
    // Each texture is free, in the decoder, ready or shown. Free ones get used oldest first, since
    // the decoder can still read a picture it put out as a reference for the ones after it.
    std::deque<int> m_freeTextures;
    std::deque<Picture> m_ready;
    int m_shown { -1 };
    double m_shownTime { 0 };
    // When it went up, for the end trace.
    double m_shownAt { 0 };
    EndTrace m_endTrace;
    // A picture from this session went up. Until one does after a seek, the one from before stays
    // up, and the audio waits.
    bool m_shownThisSession { false };
    // Screen calls the picture that's up has stayed for while the clock ran.
    unsigned m_stay { 0 };
    // The time of the unit in the decoder call, which can still come out ahead of the ones ready.
    double m_inDecoder { 0 };
    bool m_decoding { false };
    // Pictures come out late, so the decode thread leaves the next unit nothing refers to out.
    // PLAYER_CATCH_UP=0 turns it off.
    bool m_catchUp { true };
    bool m_catchUpArmed { false };
    // The wall clock time until which the screen goes through the ready pictures one at a time.
    double m_catchingUpUntil { 0 };
    // The session each texture was decoded for, on the decode thread.
    std::vector<unsigned> m_textureSession;
    uint32_t m_pictureWidth { 0 };
    uint32_t m_pictureHeight { 0 };
    // The matrix and range of the last keyframe's SPS, for the console decoder's pictures.
    Present::ColorMatrix m_pictureMatrix { Present::ColorMatrix::Bt709 };
    bool m_pictureFull { false };
    // No decoder, or one on its way down or up: the screen gets no picture meanwhile, and each of
    // its calls counts, so the decode thread can tell when the screen is done with a texture.
    bool m_decoderDown { true };
    unsigned m_screenCalls { 0 };
    // HardwareH264 lets the decoder be called, and the app has the foreground, which the audio
    // follows. A release clears both without m_lock and an acquire sets both, whichever says it
    // first. A wait that misses the release's wake sees it at its next turn.
    std::atomic<bool> m_decoderAllowed { true };
    std::atomic<bool> m_foreground { true };
    // setUpAgain() calls, under m_lock, so a setup can tell an acquire came while it ran.
    unsigned m_setUpAgains { 0 };
    // The units since the last keyframe that went into the decoder, on the decode thread, for
    // after the foreground comes back.
    std::vector<VodReader::Unit> m_backlog;
    bool m_resume { false };

    // For the log.
    unsigned m_shownCount { 0 };
    unsigned m_droppedCount { 0 };
    // Every dropped picture, for the paint workers' breaker.
    unsigned m_droppedTotal { 0 };
    // mediaStatus()'s counts for the load, under the lock.
    unsigned m_framesShown { 0 };
    unsigned m_framesDropped { 0 };
    HealthPublisher m_health;
    unsigned m_skips { 0 };
    unsigned m_catchUpSkips { 0 };
    unsigned m_catchUpB { 0 };
    unsigned m_stalls { 0 };
    // Stalls since the load, and when the last one started, for the start rule and the log.
    unsigned m_loadStalls { 0 };
    double m_stalledAt { -1 };
    unsigned m_gaps { 0 };
    Counts m_counts;

    Thread m_decodeThread;
    Thread m_audioThread;
    // What the decode thread is doing, set by it alone, and a look at the backend's threads, both
    // for the line a release that gave up writes.
    DecodePhase m_phase;
    ThreadWatch m_watch;
};

} // namespace Media
