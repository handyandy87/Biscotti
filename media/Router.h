// The player the page and the screen see. A load reports Loading and probes the URL on a thread of
// its own: an HLS URL gets its master and one variant's media playlist fetched, anything else
// nothing. A live playlist whose variant lists avc1 in its CODECS goes to the live backend, and
// everything else, VOD, EVENT and files, to the VOD one, which takes the live ones too when there's
// no live factory. The probe goes to that backend with the
// load. Until then the Router answers for itself and keeps what the page asked for (play, a seek,
// a quality, the volume) to hand on; after it, every call goes straight to the backend.
//
// The backend gets made and loaded on the thread that drives the View, at the first call after
// the probe is in. The page polls status() about ten times a second, so that's soon.

#pragma once

#include "Backend.h"
#include "BiscottiPlayer.h"
#include "Fetcher.h"
#include "ScreenWake.h"
#include "Thread.h"

#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>

namespace Media {

class Router final : public Biscotti::Player, public Present::VideoSource {
public:
    using Factory = std::function<std::unique_ptr<Backend>()>;

    enum class Route {
        // Nothing loaded, a probe still going, or one that failed.
        None,
        Live,
        Vod,
    };

    using Log = std::function<void(const std::string&)>;

    // The fetcher is only used from the probe thread, one probe at a time. log gets a line for each
    // load's choice, with the URL's path only, since the query can carry a token.
    Router(std::unique_ptr<Fetcher>, Factory live, Factory vod, Log log = nullptr);
    ~Router();

    Router(const Router&) = delete;
    Router& operator=(const Router&) = delete;

    // A load during a probe stops the probe. unload destroys the backend.
    void load(const std::string& url, double startTime) override;
    void unload() override;
    // A load whose samples the page pushes through MSE: no probe, the VOD backend at once, and where
    // the samples go until the next load or unload. nullptr, with the Router in Error, when that
    // backend doesn't take them.
    SampleSink* loadSamples(const std::string& url);
    void play() override;
    void pause() override;
    void seek(double seconds) override;
    bool setQuality(int index) override;
    void setVolume(double) override;
    void setMuted(bool) override;
    Status status() override;
    // Live and on-demand from which backends it has, a seek wherever it has an on-demand one, and
    // a pick of the variants.
    Features features() override;

    // On the screen's thread.
    bool videoFrame(Present::VideoFrame&) override;

    // On ProcUI's thread, which is the screen's. A backend made while the app is in the background
    // hears foregroundReleased() before it's used.
    // An on-demand video whose app lost the foreground comes back paused where it was and never
    // plays by itself. With the rewind on it goes back to 0:00 as well, like the stock browser.
    // Live loads just stay as they were.
    void foregroundReleased();
    void foregroundAcquired();
    void setHomePause(bool on) { m_homePause = on; }
    void setHomeRewind(bool on) { m_homeRewind = on; }

    // Where this Router says it's playing, the shared one unless a check hands it its own. A
    // Router counts as playing while its backend is Playing or Buffering and the app is in the
    // foreground, and stops counting on pause, load, unload and its end.
    void setScreenWake(ScreenWake*);
    // An <audio> element's: ScreenWake hears it plays sound alone.
    void setAudioOnly() { m_audioOnly = true; }

    std::vector<TrackInfo> tracks();
    void selectTrack(TrackType, int id);
    std::vector<TextTrack> textTracks();
    std::vector<TextCue> takeTextCues();
    // Kept for each backend made after it.
    void showTextTrack(int id);
    // Kept for each backend made after it, like the volume.
    void setAudioTap(std::shared_ptr<AudioTap>);
    // Kept for each backend made after it, like the volume. Live plays at 1 whatever it is.
    void setRate(double);
    // Kept for each backend made after it, until play() or a seek, which read on.
    void setMetadataOnly(bool);
    Media::Status mediaStatus();
    Route route();

private:
    void probe(std::string url);
    bool probeHls(const std::string& url, Probe&, Error&);
    bool fetch(const std::string& url, Response&, Error&);
    bool sleep(double seconds);
    void stopProbe();
    void takeProbe();
    void install(std::unique_ptr<Backend>);
    void dropBackend();
    Status ownStatus() const;
    void log(const std::string&);
    void reportState(State);

    std::unique_ptr<Fetcher> m_fetcher;
    Factory m_liveFactory;
    Factory m_vodFactory;
    Log m_log;

    // The View's thread. It's the only one that changes m_backend, under m_frameLock.
    std::unique_ptr<Backend> m_backend;
    Route m_route { Route::None };
    State m_state { State::Idle };
    std::string m_url;
    double m_startTime { 0 };
    std::atomic<bool> m_paused { true };
    // HOME stops an on-demand video, which then comes back paused. PLAYER_HOME_PAUSE=0 in the
    // environment turns it off, and PLAYER_HOME_REWIND=1 sends it back to 0:00 too.
    bool m_homePause { true };
    bool m_homeRewind { false };
    // HLS_ALT_AUDIO and HLS_AES128, which FfmpegBackend reads too.
    bool m_separateAudio { true };
    bool m_aes128 { true };
    bool m_homeStopped { false };
    std::atomic<unsigned> m_homePauses { 0 };
    int m_quality { -1 };
    double m_volume { 1 };
    bool m_muted { false };
    double m_rate { 1 };
    std::shared_ptr<AudioTap> m_tap;
    bool m_metadataOnly { false };
    int m_textTrack { -1 };
    Error m_error;
    // Seeks that came before the backend, which it starts at the last of.
    unsigned m_earlySeeks { 0 };

    // The probe thread's answer, under m_lock.
    std::mutex m_lock;
    std::condition_variable m_wake;
    std::atomic<bool> m_stop { false };
    bool m_probeDone { false };
    bool m_probeOk { false };
    Probe m_probe;
    Error m_probeError;
    Thread m_thread;

    // The screen's side.
    std::mutex m_frameLock;
    std::condition_variable m_frameCalled;
    unsigned m_frameCalls { 0 };
    // The backend handed the screen a picture, which has to stay until the screen's next call.
    bool m_shown { false };
    std::atomic<bool> m_foreground { true };
    ScreenWake* m_screenWake;
    bool m_audioOnly { false };
};

} // namespace Media
