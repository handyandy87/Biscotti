// A page's <video> or <audio> element's player, as WebCore's media engine drives it. The app makes
// them over its own players and hands the engine a factory with Biscotti::setElementPlayers, so
// WebCore needs nothing else from the app's media code and an app that never calls it links none.
// Every call comes on the thread that drives the View, which is WebCore's main thread.

#pragma once

#include "SampleSink.h"
#include "TextTracks.h"

#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace Media {

class AudioTap;

class ElementPlayer {
public:
    // MediaPlayer's, in its order.
    enum class NetworkState {
        Empty,
        Idle,
        Loading,
        Loaded,
        FormatError,
        NetworkError,
        DecodeError,
    };
    enum class ReadyState {
        HaveNothing,
        HaveMetadata,
        HaveCurrentData,
        HaveFutureData,
        HaveEnoughData,
    };

    // What changed at a poll, each a MediaPlayer callback.
    enum Change : unsigned {
        NetworkChanged = 1 << 0,
        ReadyChanged = 1 << 1,
        DurationChanged = 1 << 2,
        SizeChanged = 1 << 3,
        CharacteristicsChanged = 1 << 4,
        FirstPicture = 1 << 5,
        BufferedChanged = 1 << 6,
        SeekableChanged = 1 << 7,
        // A seek landed: seeked() and then timeChanged().
        Seeked = 1 << 8,
        TimeChanged = 1 << 9,
        // It paused on its own, at the end or when another video took the screen.
        PausedItself = 1 << 10,
        // textTracks() changed, or takeTextCues() has some.
        TextTracksChanged = 1 << 11,
        TextCuesReady = 1 << 12,
        // The rate that plays or the most it can be moved: rateChanged().
        RateChanged = 1 << 13,
    };

    struct State {
        NetworkState network { NetworkState::Empty };
        ReadyState ready { ReadyState::HaveNothing };
        bool paused { true };
        bool seeking { false };
        bool ended { false };
        bool hasVideo { false };
        bool hasAudio { false };
        // A picture is up, so the element's box shows the screen's video.
        bool presenting { false };
        unsigned width { 0 };
        unsigned height { 0 };
        // NaN until it's known, infinity for live.
        double duration { NAN };
        std::vector<std::pair<double, double>> buffered;
        std::vector<std::pair<double, double>> seekable;
        // Where the last seek went, for seeked().
        double seekTarget { 0 };
        // The playbackRate that plays, which is the page's capped, and the most it can be: 0 when
        // every rate plays at 1, as live does, and 2 before a load says.
        double rate { 1 };
        double maxRate { 2 };
        // The pictures shown and dropped since the load, which the page's frame counts come from.
        unsigned framesShown { 0 };
        unsigned framesDropped { 0 };
    };

    // video is true for a <video> element's player, which needs the screen to play. An <audio>
    // element's plays the sound alone, whatever the file has.
    using Factory = std::function<std::unique_ptr<ElementPlayer>(bool video)>;

    virtual ~ElementPlayer() = default;

    // A load starts at 0. cancel() drops it.
    virtual void load(const std::string& url) = 0;
    // A load whose media the page pushes through MSE, with url only naming it in logs. The sink is
    // the same one for the player's life. While nothing is loaded behind it, as for a video without
    // the screen, it drops what comes and readyForMore is false. takeScreen() loads it again at
    // the time it was parked at, empty, so every track has to be configured and fed from there
    // again. nullptr when this player can't take pushed samples.
    virtual SampleSink* loadSamples(const std::string&) { return nullptr; }
    virtual void cancel() = 0;
    // preload=metadata: a load stops once it knows what the media is and has its first units, until
    // play(), a seek or a call with false. Kept from one load to the next.
    virtual void setMetadataOnly(bool) { }
    virtual void play() = 0;
    virtual void pause() = 0;
    virtual void seek(double seconds) = 0;
    virtual void setVolume(double) = 0;
    // The page's playbackRate, kept across loads. What plays is state().rate.
    virtual void setRate(double) { }
    virtual void setMuted(bool) = 0;
    // A page's Web Audio graph takes the element's audio through tap, in place of the element's own
    // voices, until it's set back to nullptr. It lasts across loads.
    virtual void setAudioTap(std::shared_ptr<AudioTap>) { }

    // A stream with variants has one above the one playing, as of the last poll, and the step up
    // asks for the next one. False for everything else.
    virtual bool hasHigherQuality() const { return false; }
    virtual bool stepQualityUp() { return false; }

    // A stream's variants as of the last poll, the one playing, -1 before there is one, and whether
    // the player picks by bandwidth. No variants for everything else.
    struct Variant {
        std::string name;
        unsigned width { 0 };
        unsigned height { 0 };
        unsigned bandwidth { 0 };
        double frameRate { 0 };
    };
    struct Qualities {
        std::vector<Variant> variants;
        int playing { -1 };
        bool automatic { true };
    };
    virtual Qualities qualities() const { return { }; }
    // A variant to stay on, or -1 for the player's own pick. False when there's nothing to pick.
    virtual bool setQuality(int) { return false; }

    // The media's audio tracks as of the last poll, by name and language, and the one playing. None
    // with fewer than two.
    struct AudioTrack {
        std::string label;
        std::string language;
    };
    struct AudioTracks {
        std::vector<AudioTrack> tracks;
        int playing { -1 };
    };
    virtual AudioTracks audioTracks() const { return { }; }
    // An index into audioTracks() to play. The media starts over where it is. False when there's
    // nothing to pick.
    virtual bool setAudioTrack(int) { return false; }

    // The stream's own subtitles and captions as of the last poll, the cues found since the last
    // call, and the track whose cues get fetched, -1 for none. None for a file or pushed samples.
    virtual std::vector<TextTrack> textTracks() const { return { }; }
    virtual std::vector<TextCue> takeTextCues() { return { }; }
    virtual void showTextTrack(int) { }
    // Reads the player's status and says what changed since the last poll, as Change bits. now is
    // seconds on a steady clock, the same one currentTime() gets.
    virtual unsigned poll(double now) = 0;
    // As of the last poll, except paused, seeking and seekTarget, which play(), pause() and seek()
    // set at once.
    virtual const State& state() const = 0;
    // The last poll's position, plus the time since at the rate while it plays, up to the duration.
    virtual double currentTime(double now) const = 0;
    // Whether the end of what's buffered moved since the last call.
    virtual bool loadingProgressed() = 0;

    // One video plays at a time, since there's one decoder and one video box. takeScreen() makes
    // this the player the screen shows, loading what was parked where it was left. park() gives the
    // screen and the decoder up and pauses, keeping the position for the next takeScreen().
    virtual void takeScreen() = 0;
    virtual void park() = 0;
    virtual bool hasScreen() const = 0;
};

// Fills player from an app's factory unless it has one already. False with player left null when
// there's no factory or it gives null, so the element's load fails instead of using it.
inline bool makePlayer(std::unique_ptr<ElementPlayer>& player,
    const std::function<std::unique_ptr<ElementPlayer>(bool video)>& factory, bool video)
{
    if (player)
        return true;
    if (!factory)
        return false;
    player = factory(video);
    return player != nullptr;
}

} // namespace Media
