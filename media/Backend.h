// One way of playing something, behind the Router: live HLS on the console's H.264 decoder, or VOD,
// a playlist still growing and files on the other. Each is a Player the page drives and a
// VideoSource the screen asks for pictures, and the Router hands every call on as it comes.

#pragma once

#include "Demuxer.h"
#include "Hls.h"
#include "SampleSink.h"
#include "Screen.h"
#include "TextTracks.h"
#include "BiscottiPlayer.h"

#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace Media {

class AudioTap;

enum class TrackType {
    Audio,
    Text,
};

struct TrackInfo {
    TrackType kind { TrackType::Audio };
    // What selectTrack() takes.
    int id { 0 };
    std::string label;
    std::string language;
    bool selected { false };
};

// Player::Status plus what a page's media element needs and Starshot doesn't read.
struct Status : Biscotti::Player::Status {
    bool live { false };
    // Where a seek can land, in seconds.
    std::vector<std::pair<double, double>> seekable;
    std::vector<TrackInfo> tracks;
    // What the load has turned up so far. Once seen, each stays until the next load.
    bool hasVideo { false };
    bool hasAudio { false };
    // The first picture is decoded, or with no video the first audio is ready to play.
    bool presenting { false };
    // How many of the seek() calls since the load have landed. A seek lands once what's at or after
    // its time is ready to show, or once nothing will come of it: a seek on live, before anything
    // loaded, or into an error. A seek over one still going lands both at once.
    unsigned seekGeneration { 0 };
    // How many times the Router paused the load coming back from HOME.
    unsigned homePauses { 0 };
    // The playbackRate that plays and the most it can be, 0 for a backend that plays every rate at
    // 1, as live does.
    double rate { 1 };
    double maxRate { 0 };
    // The pictures shown and the ones dropped since the load, for the element's frame counts.
    unsigned framesShown { 0 };
    unsigned framesDropped { 0 };
};

// What the Router fetched to pick a backend. It goes to the backend with the load, so nothing gets
// fetched twice.
struct Probe {
    // False for a URL that isn't HLS, which the Router doesn't fetch. The rest stays empty then.
    bool hls { false };
    // The master playlist as it came, empty when the URL was a media playlist.
    std::string master;
    // The master's variants in its own order, and the one the media playlist below came from, -1
    // with no master.
    std::vector<Hls::Variant> variants;
    int variant { -1 };
    std::string mediaUrl;
    std::string media;
    // The URLs the master and the media playlist answered from after redirects, empty when it's
    // the one asked for.
    std::string masterFrom;
    std::string mediaFrom;
    Hls::MediaPlaylist playlist;
    // No ENDLIST, no PLAYLIST-TYPE:EVENT and avc1 in the variant's CODECS.
    bool live { false };
    // Why only the VOD backend plays it even live, empty when either can: the variant's audio
    // comes from its own rendition playlist, or its segments are encrypted.
    std::string vodOnly;
};

class Backend : public Biscotti::Player, public Present::VideoSource {
public:
    // A load with what the Router's probe fetched. A backend that can't use it loads the URL and
    // fetches again.
    virtual void loadProbed(const std::string& url, double startTime, const Probe&) { load(url, startTime); }

    // The app gave up the foreground or got it back. Called on ProcUI's thread.
    virtual void foregroundReleased() { }
    virtual void foregroundAcquired() { }

    // Audio and text tracks, for pages that pick one. Twitch has none to pick.
    virtual std::vector<TrackInfo> tracks() { return { }; }
    virtual void selectTrack(TrackType, int) { }

    // preload=metadata: the next load stops once it has what says what the media is and its first
    // picture, until play(), a seek or a call with false. Kept from one load to the next.
    virtual void setMetadataOnly(bool) { }
    // Subtitles and captions the stream carries, for a media element's in-band text tracks: the
    // tracks as of now, the cues found since the last call, and the track whose cues get fetched,
    // -1 for none. A 608 track's cues come whatever's picked, since they cost no fetch.
    virtual std::vector<TextTrack> textTracks() { return { }; }
    virtual std::vector<TextCue> takeTextCues() { return { }; }
    virtual void showTextTrack(int) { }

    // A load whose media the page pushes in place of fetching the URL, which only names it in
    // errors, and where the samples go. The sink lasts until the next load or unload. nullptr when
    // this backend only takes URLs.
    virtual SampleSink* loadSamples(const std::string&) { return nullptr; }

    // Where the decoded audio goes besides the output, for a page's Web Audio graph, which plays it
    // in place of the output: the output's voices go quiet while there's a tap, and the tap gets the
    // volume. nullptr gives the voices back. A backend without it leaves the graph silent.
    virtual void setAudioTap(std::shared_ptr<AudioTap>) { }

    // The page's playbackRate. What plays is mediaStatus().rate, which the most this media plays at
    // caps. Kept from one load to the next. A backend without it plays at 1.
    virtual void setRate(double) { }

    // status() with the rest filled in. The default only knows live from an infinite duration.
    virtual Media::Status mediaStatus()
    {
        Media::Status status;
        static_cast<Biscotti::Player::Status&>(status) = this->status();
        status.live = std::isinf(status.duration);
        status.tracks = tracks();
        return status;
    }
};

} // namespace Media
