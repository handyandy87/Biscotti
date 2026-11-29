// A player that plays nothing, for checking a page's player controls against the engine before a
// real player exists. It logs every call, walks through the states on a clock (loading for 1.5 s,
// then ready, then playing once asked to), and makes up a five-rung ladder like Twitch's. A live
// URL (/api/channel/hls/) has no end; anything else lasts an hour. "fail <status>" in the file
// given to it makes every load fail with that HTTP status. "ad <at> <seconds> [<ads>]" gives a live
// load a break of that many ads, each that long, from <at> seconds in: a pre-roll at 0, a mid-roll
// after.

#pragma once

#include "Biscotti.h"

#include <functional>
#include <string>

class StandInPlayer final : public Biscotti::Player {
public:
    StandInPlayer(const std::string& configPath, std::function<void(const std::string&)>&& log);

    void load(const std::string& url, double startTime) override;
    void unload() override;
    void play() override;
    void pause() override;
    void seek(double seconds) override;
    bool setQuality(int index) override;
    void setVolume(double) override;
    void setMuted(bool) override;
    Status status() override;
    Features features() override { return { true, true, true, true, true }; }

private:
    void advance();
    void advanceAd();
    void log(const char* format, ...) __attribute__((format(printf, 2, 3)));

    std::function<void(const std::string&)> m_log;
    int m_failStatus { 0 };
    // The live break "ad" asks for, and whether this load is live.
    double m_adAt { -1 };
    double m_adLength { 0 };
    int m_adCount { 1 };
    bool m_live { false };
    Status m_status;
    std::string m_url;
    // When the current wait (loading, buffering) ends, in seconds on the app's clock, and whether
    // the page has asked it to play.
    double m_waitUntil { 0 };
    bool m_wantsPlay { false };
    double m_clock { 0 };
};
