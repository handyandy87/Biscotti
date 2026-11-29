// The player an app gives the page's window.wiiu.player, and the screen's video source: a Router
// that sends live streams to a StreamPlayer and everything else, VOD, EVENT playlists and files, to
// an FfmpegBackend. PLAYER_ROUTER=0 in the environment makes it a StreamPlayer alone.
//
// Make it after the engine is up, since the engine sets up the network and the audio the players
// use, and end it before the engine goes. It sets the decoder's memory aside when it's made, so make
// it early. The Router hears the foreground from HardwareH264's own ProcUI callbacks.
//
// Provisional.

#pragma once

#include "Screen.h"
#include "BiscottiPlayer.h"

#include <functional>
#include <memory>
#include <string>

namespace Media {

class Router;
class StreamPlayer;

class PagePlayer {
public:
    struct Options {
        // PEM roots for HTTPS.
        std::string caFile;
        std::string userAgent;
        // Where the players' lines go, and the Router's.
        std::function<void(const std::string&)> log;
        // StreamPlayer's file for the first video units, for playertest to replay. Empty for none.
        std::string dumpPath;
        // Files, a clip's MP4, that are taller or faster than this fail to open. 0 for no limit.
        uint32_t fileMaxHeight { 0 };
        // The pixels a second, width times height times frame rate, the live player lists a
        // variant up to. 70 million takes 720p60 and not 1080p60; 0 for no limit.
        double maxPixelRate { 70e6 };
    };

    explicit PagePlayer(Options);
    ~PagePlayer();

    PagePlayer(const PagePlayer&) = delete;
    PagePlayer& operator=(const PagePlayer&) = delete;

    Biscotti::Player& player();
    Present::VideoSource& videoSource();
    // Null with PLAYER_ROUTER=0.
    Router* router() { return m_router.get(); }

private:
    std::unique_ptr<StreamPlayer> m_streamPlayer;
    std::unique_ptr<Router> m_router;
};

// A Router over the same two backends, live to StreamPlayer and the rest to FfmpegBackend, with
// nothing listening for the foreground yet. audioOnly sends everything to FfmpegBackend and has it
// play the sound alone, never touching the decoder.
std::unique_ptr<Router> makeRouter(const PagePlayer::Options&, bool audioOnly = false);

} // namespace Media
