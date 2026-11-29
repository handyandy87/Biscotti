// Follows an HLS stream on a thread of its own and hands over its bytes in order: the master
// playlist when there is one, then a variant's init segment and media segments. A live playlist
// gets reloaded as it grows and the stream starts three segments back from its end, the way
// Twitch's own player starts, or two back when the connection is known to carry the variant twice
// over, or where EXT-X-START says, and at the start of an ad that lands inside. Its segments go by
// MEDIA-SEQUENCE, since their URLs change from one load to the next, and one that falls behind the
// window skips ahead to near its end. A session that switches to the broadcast's numbers after a
// pre-roll carries on from the same segment, mapped by EXT-X-TWITCH-LIVE-SEQUENCE or by program
// date. During an ad the variant holds: the stream's own pick waits, and so does one the client
// asks for, until a live segment is next. It ends after three polls running that fail, list nothing
// or say ENDLIST, once the master, asked one more time, has no new URL for it. When neither the
// playlist nor the master answered, or both answered with a server error, it keeps polling both
// instead, further apart each time, for as long as setReconnect() says, and carries on from where
// it was once one answers. A live segment that doesn't come for the same reason waits for the next
// reload and gets one more try before it's skipped. A playlist that has ended (a VOD) starts at the
// segment holding the
// start time and doesn't get reloaded, and a seek moves it to another segment on the same thread
// with the playlists it already has, or onto another variant with that one's playlist. An event playlist, the VOD of a broadcast still going,
// starts like a VOD and gets reloaded like live until it ends. The stream only fetches while its
// client has less than a set amount of media ahead of what's playing.
//
// With separate audio on, a variant whose AUDIO group picks a rendition with a URI gets that
// rendition's media playlist followed beside its own, on the same thread: after each of the
// variant's segments, the audio's come until they reach as far, so at a discontinuity the video's
// segment always goes first. The two playlists start at the segment holding the start time, or live
// at the same program date or the same distance from their ends. Each reloads, ends and fails on its
// own rules, and a live pair ends when either one does. Segments with a byte range get just that
// range, and ones under an AES-128 key get decrypted before they go out.

#pragma once

#include "Fetcher.h"
#include "Hls.h"
#include "Thread.h"
#include "Throughput.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>

namespace Media {

class HlsStream {
public:
    enum class Fetch { Playlist, Init, Segment, Key };
    // "playlist", "init", "segment" or "key", for the log.
    static const char* name(Fetch);

    struct Chunk {
        // An init segment, which a demuxer starts over from.
        bool init { false };
        const uint8_t* data { nullptr };
        size_t size { 0 };
        // The media segment's, or for an init the one it goes in front of.
        uint64_t sequence { 0 };
        // Where the segment starts, in seconds from the playlist's first segment.
        double start { 0 };
        // Its times don't follow on from what came before: a discontinuity, a new variant, or the
        // first segment.
        bool discontinuity { false };
        int variant { 0 };
        // A stitched ad's segment, and whether it's the first one handed of that ad: its cue
        // differs from the last segment's, or it follows a discontinuity or live.
        bool ad { false };
        bool adStart { false };
        // The ad's cue when adStart and the playlist has one, else empty.
        Hls::AdCue cue;
        // Its EXT-X-PROGRAM-DATE-TIME in Unix seconds, -1 when it has none.
        double programTime { -1 };
        // From the audio rendition's playlist rather than the variant's.
        bool altAudio { false };
        // The segment's discontinuity sequence, the same in every rendition for the same media.
        uint64_t discontinuitySequence { 0 };
        // The number seek() gave for the seek this chunk comes after, 0 before any since start().
        unsigned seek { 0 };
    };

    // The audio renditions of the playing variant's group, and which one plays.
    struct AudioTracks {
        std::vector<Hls::Rendition> renditions;
        // Index into renditions, -1 with none.
        int chosen { -1 };
        // The chosen one comes from its own playlist, beside the variant, rather than in the
        // variant's segments.
        bool separate { false };
        // What got chosen and why, or why there's no separate audio, for the log.
        std::string reason;
    };

    // AES-128-CBC with PKCS#7 padding over data in place, with a 16-byte key and IV. False when it
    // doesn't decrypt, with error saying why.
    using Decrypt = std::function<bool(const uint8_t* key, const uint8_t* iv, std::vector<uint8_t>& data, std::string& error)>;

    // Called on the stream's thread.
    class Client {
    public:
        virtual ~Client() = default;
        // The master playlist's variants, once, before anything else: video by bandwidth, highest
        // first, then audio only, so an index means the same variant each time the master gets
        // fetched. Empty when the URL was a media playlist.
        virtual void variants(const std::vector<Hls::Variant>&) = 0;
        // Before variants(), once for the master the stream starts from and not when it's asked
        // again: a line saying how many of its variants there were, how many stayed out of the
        // list, and why.
        virtual void filtered(const std::string& /* summary */) { }
        // With filtered(): the master's variants by name, size, frame rate and bit rate, the ones
        // listed and the ones left out with the reason for each.
        virtual void listed(const std::string& /* line */) { }
        // The variant a start begins on and why: the page asked for it, or the stream picked it.
        virtual void chose(const Hls::Variant&, const std::string& /* why */) { }
        // The media playlist is in: whether it's live, and its length when it isn't. Called again
        // each time a playlist that isn't live grows.
        virtual void playlist(bool live, double duration) = 0;
        // Returns false to stop the stream.
        virtual bool chunk(const Chunk&) = 0;
        // Seconds of media the client holds that haven't played.
        virtual double ahead() = 0;
        // Bytes the client holds for what hasn't played, for setMaxAheadBytes(). 0 when it doesn't
        // count them.
        virtual uint64_t aheadBytes() { return 0; }
        // A playlist or segment didn't come. status is the HTTP status, 0 when nothing answered,
        // and body the start of the answer.
        virtual void failed(int status, const std::string& url, const std::string& body, const std::string& message) = 0;
        // Every segment of a playlist that has ended went out, or a live stream stopped listing any
        // with no failure to tell.
        virtual void ended() = 0;
        // Each answer as it comes, or each failure, with how long it took, for tracing. sequence
        // is a segment's.
        virtual void fetched(Fetch, uint64_t /* sequence */, const Response&) { }
        // A request failed and goes again after wait seconds, with ahead seconds buffered. failed
        // counts its tries so far, and linkBack says the network link was down and came back.
        virtual void retrying(Fetch, int /* failed */, double /* wait */, double /* ahead */, bool /* linkBack */) { }
        // The stream's own pick moved to variant from the next segment on, since segments have
        // been coming at throughput bits a second.
        virtual void picked(const Hls::Variant&, double /* throughput */) { }
        // After variants(), and again whenever the audio changes: a variant switch to another
        // group, or a rendition whose playlist failed. Chunks after it follow what it says.
        virtual void audioChanged(const AudioTracks&) { }
        // An EXT-X-GAP segment skipped without a fetch: the next chunk comes after a
        // discontinuity, duration seconds on. alternate is true for an audio rendition's.
        virtual void gap(uint64_t /* sequence */, double /* duration */, bool /* alternate */) { }
        // A live stream's polls stopped answering and it keeps trying, or one answered again after
        // seconds of trying.
        virtual void reconnecting(bool /* on */, double /* seconds */) { }
        // Where a live stream starts on its first load: segments back from the end, -1 where
        // EXT-X-START says, and why.
        virtual void liveStarted(int /* segments */, const std::string& /* why */) { }
        // A seek() taken: the stream goes on from the segment numbered sequence, which starts at
        // segmentStart seconds, and cut says a fetch stopped partway for it. variant is the one it
        // moved onto, null when it stays on the one playing, and fetched says its playlist had to
        // be asked for.
        virtual void seeked(double /* startTime */, uint64_t /* sequence */, double /* segmentStart */, bool /* cut */,
            const Hls::Variant* /* variant */, bool /* fetched */) { }
    };

    // Fetches no further ahead than maxAhead seconds. A variant of its own choosing is no taller
    // than maxHeight: before any segment has come the tallest, and after each one the highest the
    // connection carries, going by how fast segments have come over every start so far. On the
    // console the stream's thread runs on core, at priority.
    HlsStream(Fetcher&, Client&, double maxAhead, uint32_t maxHeight, int core = -1, int priority = 18);
    ~HlsStream();

    HlsStream(const HlsStream&) = delete;
    HlsStream& operator=(const HlsStream&) = delete;

    // Which of a master's variants the client can play. Variants with a video codec other than
    // avc1 and portrait ones stay out of the list it hears and picks from whatever this says, and
    // so do the ones this says no to. If that leaves no video, the avc1 variant with the least
    // bandwidth stays. Before start().
    void setPlayable(std::function<bool(const Hls::Variant&)>);
    // Why the client's decoder can't hold a variant's pictures, empty when it can. A variant it
    // gives a reason for stays out of the list as "too big", the way setPlayable's do. Before start().
    void setDecodable(std::function<std::string(const Hls::Variant&)>);
    // Pictures of width by height didn't decode after all: from the next pick on, the stream's own
    // pick leaves out every variant with at least that many pixels while one with fewer is left.
    // Kept until start() with another URL. Any thread.
    void refusePictures(uint32_t width, uint32_t height);

    // Whether an audio rendition with a URI gets followed beside the variant. Off, the variant's
    // segments are all there is, the way it was before renditions were read. Before start().
    void setSeparateAudio(bool);
    // The language whose rendition plays when the group has no DEFAULT=YES one, as a BCP 47 tag
    // ("en", "pt-BR"); its first part is what's compared. Before start().
    void setAudioLanguage(const std::string&);
    // Stops fetching while the client holds this many bytes ahead, as well as maxAhead seconds. 0,
    // the default, leaves bytes out. The fetch goes on below kBytesFloor seconds ahead whatever it
    // holds, so a segment bigger than the cap still plays and the decoder never runs dry for it.
    // Before start().
    void setMaxAheadBytes(uint64_t);
    static constexpr double kBytesFloor = 3;
    // Whether an audio codec as CODECS writes it ("mp4a.40.2", "ec-3") can play. A group whose
    // variant lists audio codecs and none of them can play stays out. Before start().
    void setAudioPlayable(std::function<bool(const std::string&)>);
    // What decrypts AES-128 segments. Without one they fail. Before start().
    void setDecrypt(Decrypt);
    // How long a live stream keeps polling while nothing answers before it gives up, 60 s unless
    // this says, 0 to end after the three polls and the master. Before start().
    void setReconnect(double seconds);
    // How many segments back from the end a live stream starts. 0 has the stream pick: two when
    // the variant's bandwidth is at most half of rate, the bits a second segments came at before
    // (from this stream's own earlier starts, else rate), and three otherwise. Before start().
    void setLiveStart(int segments, double rate = 0);
    // The playing group's renditions and which one plays, and every EXT-X-MEDIA the master listed.
    AudioTracks audioTracks();
    std::vector<Hls::Rendition> renditions();
    // index is into audioTracks()'s renditions, -1 for the stream's own pick. It goes by name, so
    // it holds across a switch to a variant whose group lists the same names, and takes effect at
    // the next start() or a seek() with audioAgain.
    void setAudioRendition(int index);
    // On, a playlist that has ended keeps its thread after the last segment, waiting for a seek()
    // until stop(). Off, the thread ends there and only start() goes on. Before start().
    void setKeepAfterEnd(bool);

    // variant is an index into the master's variants, or -1 for the stream to pick.
    bool start(const std::string& url, double startTime, int variant);
    void stop();
    // What seek() takes for a variant to stay on the one playing.
    static constexpr int kKeepVariant = -2;
    // A playlist that has ended goes on from the segment holding startTime: the fetch in flight
    // stops, what was asked before is dropped, and an init goes out again before the first segment,
    // as after a discontinuity. variant moves it onto another of the master's variants (-1 for the
    // stream's pick), whose playlist is fetched unless it's the one last loaded, and audioAgain
    // takes the rendition setAudioRendition() last asked for. A burst of seeks lands on the last.
    // Returns the seek's number, which the chunks after it carry, or 0 when the stream can't
    // (live, an event playlist, before the playlist is in, or a thread that has ended), and
    // start() is the way.
    unsigned seek(double startTime, int variant = kKeepVariant, bool audioAgain = false);

    // From the next segment on, or during an ad from the first live one. -1 hands the choice back
    // to the stream.
    void setVariant(int);
    // The variant playing and whether the stream picked it.
    int variant() const { return m_variant; }
    bool picking() const { return m_picking; }
    // Bits a second segments have been coming at, 0 before any came.
    uint32_t throughput() const { return m_throughput; }
    // While a live stream is at its edge, fetching the newest segment its playlist lists or
    // waiting for the next one, the seconds a fresh start three back would hold: three of the
    // newest segments' length. 0 anywhere else.
    double edgeCushion() const { return m_edgeCushion; }

    // The stream's thread, for tracing.
    Thread& thread() { return m_thread; }

    // The pick among a group's renditions: the one named wanted, else DEFAULT=YES, else the first
    // whose LANGUAGE matches language, else the first. -1 for an empty group.
    static int chooseAudio(const std::vector<Hls::Rendition>& group, const std::string& wanted, const std::string& language);

private:
    // The audio rendition followed beside the variant. Only the stream's thread's.
    struct AudioFeed {
        // Its media playlist, empty with no separate audio.
        std::string url;
        // Its playlist has loaded once, and whether that one was live.
        bool loaded { false };
        bool live { false };
        // Every segment of a playlist that has ended went out.
        bool ended { false };
        Hls::MediaPlaylist playlist;
        size_t next { 0 };
        bool haveLast { false };
        uint64_t last { 0 };
        // The last init's URI, range and key, as initIdentity puts them.
        std::string init;
        std::vector<uint8_t> initBody;
        bool discontinuity { true };
        // A seek moved it: its init goes out again before the next segment.
        bool initAgain { false };
        // Where its next segment starts, in seconds from where it started.
        double position { 0 };
        int deadPolls { 0 };
        // Whether the master has been asked for a new URL since a poll last answered, and while
        // polls get no answer, since when.
        bool masterAsked { false };
        bool reconnecting { false };
        std::chrono::steady_clock::time_point reconnectStarted;
    };

    // A key fetched, by URI. Only the stream's thread's, and never logged.
    struct KeyCache {
        std::string uri;
        uint8_t bytes[16] {};
        bool valid { false };
    };

    void run(std::string url, double startTime);
    // Up to tries times while nothing answers or the server fails. With report, the client hears
    // about a fetch that failed in the end. range, when it has a length, is all that gets asked for.
    bool fetch(const std::string& url, Response&, bool report, int tries, Fetch, uint64_t sequence = 0,
        const Hls::ByteRange* range = nullptr);
    // A segment's or an init's bytes, the way fetch() gets them, decrypted when they're under a key.
    // A key or a decryption that fails is reported when report says, and doesn't get tried again.
    bool fetchMedia(const std::string& url, const Hls::ByteRange&, const Hls::Key&, uint64_t sequence, Response&,
        bool report, int tries, Fetch);
    void reportFailure(const std::string& url, const Response&);
    // A master's variants, video by bandwidth then audio only, the ones the client can't play left
    // out. summary gets the filter's line, renditions the master's EXT-X-MEDIA entries, and
    // detail each variant with its reason when it's out.
    bool variantsOf(const std::string& text, const std::string& url, std::vector<Hls::Variant>&,
        std::string& error, std::string* summary = nullptr, std::vector<Hls::Rendition>* renditions = nullptr,
        std::string* detail = nullptr) const;
    // The audio for variant from the master's renditions: what the client hears in audioTracks()
    // and the URL the feed follows, empty when the audio is in the variant's segments.
    AudioTracks audioFor(const Hls::Variant&, const std::vector<Hls::Rendition>&, const std::string& wanted) const;
    // Loads or reloads the audio's playlist. On the first load it starts where the variant did:
    // at startTime, or live at the program date mainTime or fromEnd seconds before the end of its
    // window. False when the stream has to stop; a first load that fails turns the feed off. After
    // kDeadPolls live polls that failed, askMaster fetches the master into its response and is true
    // when that gave the feed a new URL; polls with no answer go on for the reconnect time.
    bool loadAudio(AudioFeed&, double startTime, double mainTime, double fromEnd, const std::function<bool(Response&)>& askMaster);
    // Moves a feed whose playlist has ended to the segment holding startTime.
    static void seekAudio(AudioFeed&, double startTime);
    // Whether a seek waits to be taken, and takes it: where to, its number, and whether a fetch
    // stopped for it.
    bool seekWanted();
    // At maxAhead seconds, or at the byte cap with kBytesFloor seconds or more ahead.
    bool aheadFull();
    // variant is the one asked for with the seek or since the last look, kNoVariantAsked for none.
    bool takeSeek(double& startTime, unsigned& number, bool& cut, int& variant, bool& audioAgain);
    // The stream has handed its last segment: true when no seek waits, and unless it's kept after
    // the end, seek() turns the stream down from then on.
    bool finishing();
    // After the end: waits for a seek or a stop, true for a seek.
    bool waitForSeek();
    // A fetch or a pause stopped for a seek rather than a stop.
    bool cutForSeek() const { return m_cancel && !m_stop; }
    // Hands the audio's segments until it reaches until, in the feed's own seconds, or its playlist
    // runs out. False when the stream has to stop.
    bool feedAudio(AudioFeed&, double until);
    // Takes the variants the client can't play out of a master's list and returns the line the
    // client hears about it.
    std::string filter(std::vector<Hls::Variant>&, std::string* detail = nullptr) const;
    // current is the variant playing, or -1 at the start.
    int pick(const std::vector<Hls::Variant>&, int current) const;
    bool pause(double seconds);
    // The variant asked for since the last look, or kNoVariantAsked, and forgets it.
    int takeWantedVariant();
    bool variantWanted();
    // Where a live playlist starts on its first load, or after falling behind its window: where
    // EXT-X-START says when useStart, else back segments from the end, moved to the first listed
    // segment of an ad it lands inside.
    static size_t liveStart(const Hls::MediaPlaylist&, bool useStart, int back);
    // How many back a live start goes for variant, and why, for the client.
    int liveBack(const std::vector<Hls::Variant>&, std::string& why) const;
    // Like pause(), but only a stop or a variant asked for cuts it short.
    bool pauseFully(double seconds);

    Fetcher& m_fetcher;
    Client& m_client;
    double m_maxAhead;
    uint64_t m_maxAheadBytes { 0 };
    uint32_t m_maxHeight;
    int m_core;
    int m_priority;
    std::function<bool(const Hls::Variant&)> m_playable;
    std::function<std::string(const Hls::Variant&)> m_decodable;
    // Pixels a picture the stream picks stays under, 0 for no limit, and the URL it's for.
    std::atomic<uint64_t> m_refusedPixels { 0 };
    std::string m_refusedUrl;
    bool m_separateAudio { false };
    std::string m_audioLanguage;
    std::function<bool(const std::string&)> m_audioPlayable;
    Decrypt m_decrypt;
    double m_reconnectFor { 60 };
    bool m_keepAfterEnd { false };
    int m_liveStartSetting { 0 };
    double m_liveStartRate { 0 };
    // The last few keys, enough for a variant's and its audio's to take turns.
    KeyCache m_keys[4];
    size_t m_nextKey { 0 };
    Thread m_thread;
    // Plain loads and stores only: the stream's thread and the ones calling in can be on
    // different cores, where Espresso gets GCC's read-modify-write atomics wrong. What needs more
    // goes under m_lock.
    std::atomic<bool> m_stop { false };
    // What fetches and pauses stop on: a stop, or a seek to take. Set under m_lock.
    std::atomic<bool> m_cancel { false };
    // A fetch is waiting on the network.
    std::atomic<bool> m_fetching { false };
    // The seek number the stream's chunks carry. Only the stream's thread's after start().
    unsigned m_handedSeek { 0 };
    std::atomic<int> m_variant { 0 };
    std::atomic<bool> m_picking { true };
    std::atomic<uint32_t> m_throughput { 0 };
    // A float, which Espresso loads and stores in one instruction, where a double's atomics go
    // through libatomic.
    std::atomic<float> m_edgeCushion { 0 };
    // Only the stream's thread's, and kept from one start to the next.
    Throughput m_segments;
    std::mutex m_lock;
    // Under m_lock.
    int m_wantedVariant { -2 };
    std::condition_variable m_wake;
    // Counts wakes (a stop, a seek, a variant asked), under m_lock, so a wait can tell one came.
    unsigned m_wakes { 0 };
    // Under m_lock: what audioTracks() and renditions() answer, and the name setAudioRendition()
    // asked for.
    AudioTracks m_audioTracks;
    std::vector<Hls::Rendition> m_renditions;
    std::string m_wantedAudio;
    // Under m_lock: seek() can move the stream, a seek waits with its time and number, and a fetch
    // stopped for one.
    bool m_seekable { false };
    bool m_seekWaiting { false };
    double m_seekTo { 0 };
    unsigned m_seeks { 0 };
    bool m_seekCut { false };
    bool m_audioAgain { false };
};

} // namespace Media
