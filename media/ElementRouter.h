// An element's player over a Router of its own, and what a page's element players share: the one
// video the screen shows, the count of audio elements and the foreground.
//
// A <video> element's Router only loads while it has the screen, since the backends take the one
// decoder at their first picture and keep it until they unload. The first video to load takes the
// screen when nobody has it, and the engine gives it to each video that plays. One without it is
// parked: nothing loaded, and it reports metadata, the position it was left at and HaveEnoughData,
// so the element's play() reaches it and takes the screen back. <audio> elements load right away,
// up to kAudioElements at once, and never touch the screen. Their Routers play the sound alone, so a
// file with video never takes the decoder from a <video>, and they read as having no video. A pushed
// load (MSE) goes the same way with no probe, and a parked one drops the samples it's given until it
// has the screen again.
//
// How Router states read to the element (readyState, networkState):
//   Idle                                     HaveNothing, Empty
//   Loading, duration unknown                HaveNothing, Loading
//   Loading or Ready, duration known, no picture yet
//                                            HaveMetadata, Loading
//   Ready or Paused with a picture up        HaveEnoughData, Idle (the backends run ahead)
//   Playing                                  HaveEnoughData, Loading
//   Buffering, or Loading after a seek       HaveCurrentData, Loading
//   Ended                                    HaveEnoughData, Idle
//   Error                                    as it was; NetworkError for an HTTP status, else
//                                            FormatError before metadata and DecodeError after

#pragma once

#include "Backend.h"
#include "ElementPlayer.h"
#include "QualityStep.h"
#include "Screen.h"

#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace Media {

class Router;

class ElementHub final : public Present::VideoSource {
public:
    static constexpr unsigned kAudioElements = 8;

    // The screen's thread: the picture of the player that has the screen.
    bool videoFrame(Present::VideoFrame&) override;

    // The player whose pictures the screen gets. hide() only clears it when it's that one, and no
    // call reaches it once hide() returns.
    void show(Present::VideoSource*);
    void hide(Present::VideoSource*);

    // An <audio> element's load asks for a place, and a cancel or its end gives it back.
    bool admitAudio();
    void releaseAudio();

    // The Routers that hear ProcUI's release and acquire, on ProcUI's thread. One added while the
    // app is in the background hears the release at once.
    void add(Router&);
    void remove(Router&);
    void foregroundReleased();
    void foregroundAcquired();

    // Every element's poll reports here with what it cost in microseconds and whether it found a
    // change. Once ten seconds have gone by (now is the poll's own clock, in seconds) it says what
    // the polls came to in that time and starts over, and answers the line for the log. Empty
    // until then, and when nothing polled.
    std::string pollDone(double now, double microseconds, bool changed);

private:
    std::mutex m_frameLock;
    Present::VideoSource* m_shown { nullptr };

    std::mutex m_pollLock;
    double m_pollStart { -1 };
    unsigned m_polls { 0 };
    unsigned m_pollChanges { 0 };
    double m_pollMicroseconds { 0 };
    double m_pollWorst { 0 };

    std::mutex m_lock;
    unsigned m_audio { 0 };
    std::set<Router*> m_routers;
    bool m_foreground { true };
};

class ElementRouter final : public ElementPlayer {
public:
    using Log = std::function<void(const std::string&)>;

    ElementRouter(std::unique_ptr<Router>, bool video, ElementHub&, Log = nullptr);
    ~ElementRouter() override;

    void load(const std::string& url) override;
    SampleSink* loadSamples(const std::string& url) override;
    void cancel() override;
    void setMetadataOnly(bool) override;
    void play() override;
    void pause() override;
    void seek(double seconds) override;
    void setVolume(double) override;
    void setMuted(bool) override;
    void setRate(double) override;
    void setAudioTap(std::shared_ptr<AudioTap>) override;

    bool hasHigherQuality() const override { return m_higherQuality; }
    bool stepQualityUp() override;
    Qualities qualities() const override;
    bool setQuality(int) override;
    AudioTracks audioTracks() const override;
    bool setAudioTrack(int) override;
    std::vector<TextTrack> textTracks() const override { return m_textTracks; }
    std::vector<TextCue> takeTextCues() override;
    void showTextTrack(int) override;
    unsigned poll(double now) override;
    const State& state() const override { return m_state; }
    double currentTime(double now) const override;
    bool loadingProgressed() override;

    void takeScreen() override;
    void park() override;
    bool hasScreen() const override { return m_screen; }

    // A seek that hasn't landed after this long gets a log line.
    static constexpr double kSeekStuck = 10;
    // timeChanged() while it plays, apart from the element's own 250 ms timeupdate.
    static constexpr double kTimeChangedEvery = 1;

private:
    // The sink a pushed load hands out, which passes each call on to the loaded backend's own and
    // drops them while there's none. The duration waits for the next backend.
    class PushedSamples final : public SampleSink {
    public:
        void attach(SampleSink*);
        void configure(const Track&) override;
        void enqueue(uint32_t trackId, const Sample&, uint32_t timescale) override;
        void flush(uint32_t trackId) override;
        bool readyForMore(uint32_t trackId) override;
        void whenReadyForMore(uint32_t trackId, std::function<void()>) override;
        void endOfTrack(uint32_t trackId) override;
        void seekTo(double seconds) override;
        void setDuration(double seconds) override;

    private:
        SampleSink* m_target { nullptr };
        double m_duration { NAN };
    };

    // Everything a load or a pushed load resets. False when it doesn't load the Router now: the
    // audio limit refused it, or it's a video waiting for the screen.
    bool start(const std::string& url, bool pushed);
    void loadPushed(double at);
    State fromRouter(double now, unsigned& changes);
    unsigned pollState(double now);
    void unloadRouter();
    // The variants and audio tracks of a stream that is over, so the next one starts with none.
    void forgetStreamLists();
    void log(const char* format, ...) __attribute__((format(printf, 2, 3)));
    bool held() const { return m_holdOn && m_rate == 0; }

    std::unique_ptr<Router> m_router;
    bool m_video;
    ElementHub& m_hub;
    Log m_log;

    std::string m_url;
    bool m_pushed { false };
    PushedSamples m_samples;
    // The Router has the URL loaded, or it's parked waiting for the screen.
    bool m_loaded { false };
    bool m_parked { false };
    double m_parkedTime { 0 };
    bool m_screen { false };
    bool m_audioAdmitted { false };
    bool m_refused { false };
    bool m_paused { true };
    // The page's playbackRate.
    double m_rate { 1 };
    // Rate 0 holds the media, unless PLAYER_RATE=0 leaves rates out.
    bool m_holdOn { true };
    bool m_metadataOnly { false };

    unsigned m_seeksSent { 0 };
    bool m_seeking { false };
    double m_seekTarget { 0 };
    double m_seekAskedAt { -1 };
    bool m_seekLogged { false };

    // The last poll's position and when it was read, and whether it's moving.
    double m_lastTime { 0 };
    double m_lastPoll { 0 };
    bool m_advancing { false };
    double m_lastTimeChanged { 0 };

    State m_state;
    unsigned m_pending { 0 };
    bool m_hadMetadata { false };
    unsigned m_homePauses { 0 };
    bool m_firstPictureSent { false };
    // The variants and the one playing, as of the last poll.
    std::vector<Biscotti::Player::Quality> m_qualities;
    std::vector<TextTrack> m_textTracks;
    // The backend's audio tracks as of the last poll, and the backend's id for each.
    AudioTracks m_audioTracks;
    std::vector<int> m_audioIds;
    // What the backend listed for tracks at the last poll, so a poll that finds the same list
    // leaves m_audioTracks and m_audioIds alone.
    std::vector<TrackInfo> m_backendTracks;
    std::vector<TextCue> m_textCues;
    int m_playingQuality { -1 };
    bool m_autoQuality { true };
    bool m_higherQuality { false };
    double m_bufferedEnd { -1 };
    double m_progressEnd { -1 };
};

} // namespace Media
