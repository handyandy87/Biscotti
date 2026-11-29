#include "standin.h"

#include <coreinit/time.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <limits>

using State = Biscotti::Player::State;

static double seconds()
{
    return static_cast<double>(OSTicksToMicroseconds(OSGetSystemTime())) / 1e6;
}

// Usher's URLs carry the playback token and signature in the query, which stays out of the log.
static std::string withoutQuery(const std::string& url)
{
    auto query = url.find('?');
    return query == std::string::npos ? url : url.substr(0, query) + "?...";
}

static const char* stateName(State state)
{
    switch (state) {
    case State::Idle:
        return "idle";
    case State::Loading:
        return "loading";
    case State::Ready:
        return "ready";
    case State::Playing:
        return "playing";
    case State::Paused:
        return "paused";
    case State::Buffering:
        return "buffering";
    case State::Ended:
        return "ended";
    case State::Error:
        return "error";
    }
    return "?";
}

StandInPlayer::StandInPlayer(const std::string& configPath, std::function<void(const std::string&)>&& log)
    : m_log(std::move(log))
{
    if (FILE* file = fopen(configPath.c_str(), "r")) {
        char line[64];
        while (fgets(line, sizeof(line), file)) {
            int status;
            double at;
            double length;
            int count = 1;
            if (sscanf(line, "fail %d", &status) == 1)
                m_failStatus = status;
            else if (sscanf(line, "ad %lf %lf %d", &at, &length, &count) >= 2 && at >= 0 && length > 0 && count > 0) {
                m_adAt = at;
                m_adLength = length;
                m_adCount = count;
            }
        }
        fclose(file);
    }
    if (m_failStatus)
        this->log("stand-in player: every load fails with %d", m_failStatus);
    if (m_adAt >= 0)
        this->log("stand-in player: live has %d ads of %.1f s from %.1f s", m_adCount, m_adLength, m_adAt);
}

void StandInPlayer::log(const char* format, ...)
{
    char line[256];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(line, sizeof(line), format, arguments);
    va_end(arguments);
    m_log(line);
}

void StandInPlayer::load(const std::string& url, double startTime)
{
    log("player: load %s from %.1f s", withoutQuery(url).c_str(), startTime);
    bool live = url.find("/api/channel/hls/") != std::string::npos;
    m_url = url;
    m_live = live;
    m_status = Status { };
    m_status.state = State::Loading;
    m_wantsPlay = false;
    m_status.currentTime = live ? 0 : startTime;
    m_status.duration = live ? std::numeric_limits<double>::infinity() : 3600;
    m_status.qualities = {
        { "160p", 230000, 284, 160, 30 },
        { "360p", 630000, 640, 360, 30 },
        { "480p", 1430000, 852, 480, 30 },
        { "720p60", 3420000, 1280, 720, 60 },
        { "1080p60 (source)", 6500000, 1920, 1080, 60 },
    };
    m_status.quality = 2;
    m_status.videoWidth = 852;
    m_status.videoHeight = 480;
    m_waitUntil = seconds() + 1.5;
    m_clock = seconds();
}

void StandInPlayer::unload()
{
    log("player: unload");
    auto volume = m_status.volume;
    auto muted = m_status.muted;
    m_status = Status { };
    m_status.volume = volume;
    m_status.muted = muted;
    m_url.clear();
    m_live = false;
    m_wantsPlay = false;
}

void StandInPlayer::play()
{
    log("player: play");
    m_wantsPlay = true;
    m_status.paused = false;
    if (m_status.state == State::Ready || m_status.state == State::Paused || m_status.state == State::Ended)
        m_status.state = State::Playing;
}

void StandInPlayer::pause()
{
    log("player: pause");
    advance();
    m_wantsPlay = false;
    m_status.paused = true;
    if (m_status.state == State::Playing)
        m_status.state = State::Paused;
}

void StandInPlayer::seek(double to)
{
    log("player: seek to %.1f s", to);
    advance();
    if (m_url.empty() || std::isinf(m_status.duration))
        return;
    m_status.currentTime = std::min(to, m_status.duration);
    if (m_status.state == State::Playing || m_status.state == State::Paused || m_status.state == State::Ended) {
        m_status.state = State::Buffering;
        m_waitUntil = seconds() + 0.5;
    }
}

bool StandInPlayer::setQuality(int index)
{
    log("player: quality %d", index);
    advance();
    int count = static_cast<int>(m_status.qualities.size());
    m_status.autoQuality = index < 0;
    m_status.quality = index < 0 || index >= count ? 2 : index;
    auto& quality = m_status.qualities[m_status.quality];
    m_status.videoWidth = quality.width;
    m_status.videoHeight = quality.height;
    if (m_status.state == State::Playing) {
        m_status.state = State::Buffering;
        m_waitUntil = seconds() + 0.5;
    }
    return true;
}

void StandInPlayer::setVolume(double volume)
{
    log("player: volume %.2f", volume);
    m_status.volume = volume;
}

void StandInPlayer::setMuted(bool muted)
{
    log("player: muted %s", muted ? "yes" : "no");
    m_status.muted = muted;
}

// Moves the clock on: the end of a wait, and the position while playing.
void StandInPlayer::advance()
{
    double now = seconds();
    if (m_status.state == State::Playing) {
        m_status.currentTime += now - m_clock;
        if (m_status.currentTime >= m_status.duration) {
            m_status.currentTime = m_status.duration;
            m_status.state = State::Ended;
            m_status.paused = true;
        }
    }
    m_clock = now;
    advanceAd();

    if ((m_status.state == State::Loading || m_status.state == State::Buffering) && now >= m_waitUntil) {
        if (m_status.state == State::Loading && m_failStatus) {
            m_status.state = State::Error;
            m_status.error = { m_failStatus, m_url, "", "stand-in failure" };
        } else
            m_status.state = m_wantsPlay ? State::Playing : m_status.state == State::Loading ? State::Ready : State::Paused;
        log("player: now %s", stateName(m_status.state));
    }
}

// The ad the position is in, when there's a break.
void StandInPlayer::advanceAd()
{
    auto& ad = m_status.ad;
    double into = m_status.currentTime - m_adAt;
    int position = m_live && m_adAt >= 0 && into >= 0 ? static_cast<int>(into / m_adLength) : -1;
    if (position < 0 || position >= m_adCount) {
        if (ad.active)
            log("player: ad over at %.1f s", m_status.currentTime);
        ad = { };
        return;
    }
    if (ad.active && ad.podPosition == position)
        return;
    ad.active = true;
    ad.rollType = m_adAt > 0 ? "MIDROLL" : "PREROLL";
    ad.podPosition = position;
    ad.podLength = m_adCount;
    ad.duration = m_adLength;
    ad.startTime = m_adAt + position * m_adLength;
    log("player: ad %d of %d at %.1f s", position + 1, m_adCount, m_status.currentTime);
}

Biscotti::Player::Status StandInPlayer::status()
{
    advance();
    return m_status;
}
