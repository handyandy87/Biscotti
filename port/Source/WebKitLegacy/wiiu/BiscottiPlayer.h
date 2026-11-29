/*
 * The video player interface a page reaches as window.wiiu.player, on its own so the media layer
 * and a native app can build on it without the rest of Biscotti.h. Biscotti.h includes it.
 *
 * Each declaration's comment starts with how settled it is, as in Biscotti.h.
 */

#pragma once

#include <string>
#include <utility>
#include <vector>

namespace Biscotti {

// Public.
// A video player a page reaches as window.wiiu.player. The app makes it, plays the media and draws
// the video under the page where View::videoRect() says. The engine hands on what the page asks
// for and tells the page what status() says, about ten times a second. Every call comes on the
// thread that drives the View.
class Player {
public:
    enum class State {
        Idle,
        Loading,
        Ready,
        Playing,
        Paused,
        Buffering,
        Ended,
        Error,
    };

    struct Quality {
        // What a menu shows. Empty when the playlist names none.
        std::string name;
        unsigned bandwidth { 0 };
        unsigned width { 0 };
        unsigned height { 0 };
        double frameRate { 0 };
    };

    // Why the last load stopped. status is the HTTP status when a request failed and 0 otherwise,
    // body the start of that answer.
    struct Error {
        int status { 0 };
        std::string url;
        std::string body;
        std::string message;
    };

    // A stitched ad on screen, from the playlist's ad cue. Set when the ad's first picture plays,
    // cleared when live's does, so it's behind the fetch by what's buffered.
    struct Ad {
        bool active { false };
        // PREROLL, MIDROLL or POSTROLL, empty when the playlist didn't say.
        std::string rollType;
        // This ad's place in the break, from 0, and how many ads the break has. 0 of 0 when the
        // playlist didn't say.
        int podPosition { 0 };
        int podLength { 0 };
        // This ad's length in seconds, 0 when the playlist didn't say.
        double duration { 0 };
        // Where it started, in currentTime's seconds.
        double startTime { 0 };
    };

    // The stream's 608 captions (CC1) at the picture showing: the rows up, top to bottom, joined
    // with \n, empty when none are, and a count that moves on with each change, so the same words
    // again still count as one. startTime is when this caption came up, in currentTime's seconds.
    struct Caption {
        std::string text;
        unsigned changes { 0 };
        double startTime { 0 };
    };

    struct Status {
        State state { State::Idle };
        bool paused { true };
        double currentTime { 0 };
        // Infinity for live.
        double duration { 0 };
        std::vector<std::pair<double, double>> buffered;
        std::vector<Quality> qualities;
        // The one playing, -1 before there is one.
        int quality { -1 };
        bool autoQuality { true };
        unsigned videoWidth { 0 };
        unsigned videoHeight { 0 };
        double volume { 1 };
        bool muted { false };
        Error error;
        Ad ad;
        // A live stream's playlist stopped answering and the player keeps trying. The state is
        // buffering once what it holds runs out, and error if it gives up.
        bool reconnecting { false };
        Caption caption;
    };

    // What the player can do, for the page's window.wiiu.capabilities.player. Everything is off
    // for a player that doesn't say.
    struct Features {
        // Plays live streams, and on-demand ones: VODs, EVENT playlists or files.
        bool live { false };
        bool vod { false };
        // seek() moves the position of an on-demand stream.
        bool seek { false };
        // qualities lists a stream's variants, and setQuality() picks one.
        bool quality { false };
        // status().ad follows the stream's stitched ads.
        bool ads { false };
        // status().caption follows the stream's 608 captions.
        bool captions { false };
    };

    virtual ~Player() = default;

    // url is an HLS master or media playlist, startTime seconds into a VOD.
    virtual void load(const std::string& url, double startTime) = 0;
    virtual void unload() = 0;
    virtual void play() = 0;
    virtual void pause() = 0;
    virtual void seek(double seconds) = 0;
    // An index into qualities, or -1 for the player to pick. False when the player took neither,
    // because nothing is loaded or the index is past the list.
    virtual bool setQuality(int index) = 0;
    virtual void setVolume(double) = 0;
    virtual void setMuted(bool) = 0;
    virtual Status status() = 0;
    virtual Features features() { return { }; }
};

} // namespace Biscotti
