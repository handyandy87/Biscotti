// One HLS subtitle rendition followed beside the stream, on a thread of its own with a fetcher of
// its own: its media playlist, then its WebVTT segments from a little behind the playhead to
// kAhead past it, each read and its cues timed onto the player's timeline and handed out as WebVTT
// blocks. A segment gets fetched once, so seeking back finds its cues already handed out. A
// playlist that hasn't ended gets reloaded every target duration; live starts three segments from
// its end and goes on by sequence. Cues in a segment with X-TIMESTAMP-MAP go by the media's own
// clock, as the video's pictures do; without one they're the playlist's times, which live can't
// place, so live drops them.
#pragma once

#include "Fetcher.h"
#include "Hls.h"
#include "TextTracks.h"
#include "Thread.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>

namespace Media {

class HlsSubtitles {
public:
    static constexpr double kAhead = 30;
    static constexpr double kBehind = 5;

    // Where the player is: whether its timeline has started, the position in its seconds, the
    // seconds from the media's own clock to the position's, and whether the stream is live.
    struct Where {
        bool known { false };
        double position { 0 };
        double mediaToPlayer { 0 };
        bool live { false };
    };
    using Locate = std::function<Where()>;
    using Deliver = std::function<void(std::vector<TextCue>&&)>;
    using Log = std::function<void(const std::string&)>;

    HlsSubtitles(std::unique_ptr<Fetcher>, int track, const std::string& playlistUrl, Locate, Deliver, Log);
    ~HlsSubtitles();

    HlsSubtitles(const HlsSubtitles&) = delete;
    HlsSubtitles& operator=(const HlsSubtitles&) = delete;

    // Segments read and cues handed out so far, for the checks.
    unsigned segments() const { return m_segments; }
    unsigned cues() const { return m_cues; }

private:
    void run();
    bool loadPlaylist();
    // The next segment to fetch, -1 for none now.
    int nextSegment(const Where&);
    // False when it failed in a way that can pass, so it can be asked for again. On the last round
    // it's left out whatever the failure.
    bool readSegment(const Hls::Segment&, const Where&, bool lastRound);
    // Waits seconds or until stopped. False once stopped.
    bool wait(double seconds);
    void log(const char* format, ...);

    std::unique_ptr<Fetcher> m_fetcher;
    int m_track;
    std::string m_url;
    Locate m_locate;
    Deliver m_deliver;
    Log m_log;

    Hls::MediaPlaylist m_playlist;
    // Each segment's start in the playlist's seconds, by index.
    std::vector<double> m_starts;
    std::set<uint64_t> m_fetched;
    // VOD segments that failed in a way that can pass, and when each can be asked for again.
    std::map<uint64_t, std::chrono::steady_clock::time_point> m_later;
    // How many times each of those was put off.
    std::map<uint64_t, int> m_laterRounds;
    uint64_t m_liveNext { 0 };
    bool m_liveStarted { false };
    bool m_noMapLogged { false };
    std::atomic<unsigned> m_segments { 0 };
    std::atomic<unsigned> m_cues { 0 };

    std::atomic<bool> m_stop { false };
    std::mutex m_lock;
    std::condition_variable m_wake;
    Thread m_thread;
};

} // namespace Media
