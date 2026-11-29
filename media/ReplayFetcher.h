// A clip on disk played back as a live stream, for checking the live path without a server. The
// clip is a media playlist that has ended, as a file:// URL, with its segments and init segments
// in files. Asked for that URL, the fetcher answers a live playlist instead: the last few of the
// clip's segments, with no ENDLIST or PLAYLIST-TYPE, and MEDIA-SEQUENCE the first one's. The
// window starts with the clip's first segments listed, the way a stream that just went live looks,
// and each segment after those comes into it its own duration of wall clock after the one before
// it, counting from the first time the playlist gets asked for. Once the clip's last segment is in,
// the playlist gets ENDLIST. The files the clip lists read whole, and anything else is a 404.
// A segment the clip flags as a stitched ad stays one, titled "ad", without its cue.

#pragma once

#include "Fetcher.h"
#include "Hls.h"

#include <functional>
#include <map>
#include <mutex>

namespace Media {

class ReplayFetcher final : public Fetcher {
public:
    // The most segments the playlist lists at once, and how many it lists at the start. A live
    // stream starts three segments back from the end, so a start of three plays the clip from its
    // first segment.
    static constexpr size_t kWindow = 6;
    static constexpr size_t kStart = 3;

    // clock gives seconds, steady_clock's without one.
    explicit ReplayFetcher(std::string playlistUrl, size_t window = kWindow, size_t start = kStart,
        std::function<double()> clock = nullptr);

    // Reads the clip's playlist. False with error when it doesn't read or has no segments.
    bool load(std::string& error);
    // The URL that answers the live playlist: the clip's own.
    const std::string& url() const { return m_url; }
    size_t segments() const { return m_clip.segments.size(); }
    double duration() const;

    Response get(const std::string& url, const std::atomic<bool>& stop) override;

    // The playlist the window holds at seconds after the first one asked for.
    std::string playlistAt(double seconds) const;

private:
    // How many of the clip's segments are out at seconds.
    size_t listedAt(double seconds) const;

    std::string m_url;
    size_t m_window;
    size_t m_start;
    std::function<double()> m_clock;
    Hls::MediaPlaylist m_clip;
    // The file behind each URL the clip lists.
    std::map<std::string, std::string> m_files;
    std::mutex m_lock;
    // Under m_lock.
    bool m_started { false };
    double m_startTime { 0 };
};

} // namespace Media
