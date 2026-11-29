// Checks vodtest's step runner against a backend that plays in simulated time: FakeBackend writes
// down each call, and around it a clock moves currentTime while playing, seeks land where they're
// told to, a picture goes up a little after each load and seek, and the end turns into Ended. The
// runner's order, what it skips, what passes and what fails come out the way vodtest's log says.

#include "../../vodtest/Runner.h"
#include "FakeBackend.h"

#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace {

using State = Biscotti::Player::State;

constexpr double kFrame = 1.0 / 60;

int failures = 0;

void check(bool ok, const std::string& what)
{
    printf("%s: %s\n", ok ? "ok" : "FAIL", what.c_str());
    if (!ok)
        ++failures;
}

class SimBackend final : public Media::Backend {
public:
    SimBackend(double duration, Media::FakeBackend::Record& record)
        : m_fake("vod", record)
        , m_duration(duration)
    {
    }

    // Where a seek to a target lands, when not on it.
    std::map<double, double> landings;
    // The backend fails this long after its load, 0 for never.
    double failAfter { 0 };
    // The duration the backend gives in place of its own, 0 for its own.
    double reportedDuration { 0 };

    void setNow(double now)
    {
        double step = now - m_now;
        m_now = now;
        if ((m_state == State::Loading || m_state == State::Buffering) && now >= m_readyAt)
            m_state = m_paused ? State::Paused : State::Playing;
        if (m_state == State::Playing && !m_away) {
            m_time += step;
            if (m_time >= m_duration) {
                m_time = m_duration;
                m_state = State::Ended;
                m_paused = true;
            }
        }
        if (failAfter > 0 && m_state != State::Idle && now - m_loadAt >= failAfter) {
            m_state = State::Error;
            m_error.message = "made to fail";
        }
    }

    VodTest::Counts takeCounts()
    {
        VodTest::Counts counts;
        counts.clockRunning = m_state == State::Playing && !m_away;
        if (!m_away && m_pictureAt >= 0 && m_now >= m_pictureAt && (m_state == State::Playing || !m_pictureShown)) {
            counts.shown = 1;
            counts.offsets = 1;
            counts.offsetTotal = counts.offsetWorst = 0.004;
            m_pictureShown = true;
        }
        return counts;
    }

    void setAway(bool away) { m_away = away; }

    void load(const std::string& url, double startTime) override
    {
        m_fake.load(url, startTime);
        m_state = State::Loading;
        m_time = startTime;
        m_loadAt = m_now;
        startAgain(0.5);
    }

    void unload() override
    {
        m_fake.unload();
        m_state = State::Idle;
        m_pictureAt = -1;
    }

    void play() override
    {
        m_fake.play();
        m_paused = false;
        if (m_state == State::Ended) {
            m_time = 0;
            m_state = State::Buffering;
            startAgain(0.3);
        } else if (m_state == State::Paused || m_state == State::Ready)
            m_state = State::Playing;
    }

    void pause() override
    {
        m_fake.pause();
        m_paused = true;
    }

    void seek(double seconds) override
    {
        m_fake.seek(seconds);
        auto landing = landings.find(seconds);
        m_time = landing == landings.end() ? seconds : landing->second;
        m_state = State::Buffering;
        startAgain(0.4);
    }

    bool setQuality(int index) override { return m_fake.setQuality(index); }
    void setVolume(double volume) override { m_fake.setVolume(volume); }
    void setMuted(bool muted) override { m_fake.setMuted(muted); }
    bool videoFrame(Present::VideoFrame&) override { return false; }

    Status status() override
    {
        Status status;
        status.state = m_state;
        status.paused = m_paused;
        status.currentTime = m_time;
        status.duration = m_state == State::Idle ? 0 : reportedDuration > 0 ? reportedDuration : m_duration;
        status.error = m_error;
        return status;
    }

private:
    void startAgain(double wait)
    {
        m_readyAt = m_now + wait;
        m_pictureAt = m_now + wait - 0.1;
        m_pictureShown = false;
    }

    Media::FakeBackend m_fake;
    double m_duration;
    double m_now { 0 };
    double m_time { 0 };
    State m_state { State::Idle };
    bool m_paused { true };
    bool m_away { false };
    double m_loadAt { 0 };
    double m_readyAt { 0 };
    double m_pictureAt { -1 };
    bool m_pictureShown { false };
    Error m_error;
};

struct Run {
    std::vector<std::string> log;
    std::vector<std::string> calls;
    std::vector<std::string> failures;
    unsigned passed { 0 };

    bool logged(const std::string& text) const
    {
        for (auto& line : log) {
            if (line.find(text) != std::string::npos)
                return true;
        }
        return false;
    }
};

// Runs items on one simulated backend. With press set, HOME goes down 2 s after the prompt and the
// app comes back 4 s later, with no frames in between, the way the console stops the loop.
Run run(SimBackend& backend, Media::FakeBackend::Record& record, std::vector<VodTest::Item> items, bool press)
{
    Run result;
    double homeAsked = -1;
    VodTest::Runner::Options options;
    options.log = [&](const std::string& line) { result.log.push_back(line); };
    options.counts = [&] { return backend.takeCounts(); };
    VodTest::Runner* runnerPointer = nullptr;
    double now = 0;
    options.prompt = [&](const std::string& text) {
        if (!text.empty())
            homeAsked = now;
    };
    VodTest::Runner runner(backend, std::move(items), std::move(options));
    runnerPointer = &runner;
    for (unsigned frame = 0; frame < 60 * 60 * 20; ++frame) {
        now = frame * kFrame;
        if (press && homeAsked >= 0 && now - homeAsked >= 2) {
            homeAsked = -1;
            runnerPointer->released(now);
            backend.setAway(true);
            for (double away = 0; away < 4; away += kFrame)
                backend.setNow(now + away);
            frame += static_cast<unsigned>(4 / kFrame);
            now = frame * kFrame;
            backend.setAway(false);
            runnerPointer->acquired(now);
        }
        backend.setNow(now);
        if (!runner.tick(now))
            break;
    }
    result.calls = record.calls;
    result.failures = runner.failures();
    result.passed = runner.passed();
    for (auto& line : result.log)
        printf("    %s\n", line.c_str());
    return result;
}

std::string joined(const std::vector<std::string>& calls)
{
    std::string text;
    for (auto& call : calls) {
        if (call.find(" made") != std::string::npos || call.find(" destroyed") != std::string::npos)
            continue;
        text += (text.empty() ? "" : ", ") + call;
    }
    return text;
}

void wholeRun()
{
    printf("a 70 s clip with HOME\n");
    Media::FakeBackend::Record record;
    SimBackend backend(70, record);
    auto result = run(backend, record, { { "clip", "file:///clip/stream.m3u8", 70, true } }, true);
    check(joined(result.calls)
            == "vod load file:///clip/stream.m3u8 0, vod play, vod seek 0, vod seek 35, vod seek 12, vod seek 60, vod seek 69, "
               "vod play, vod unload",
        "loads, seeks to 0, 35, 12, 60 and a second before the end, plays after Ended: " + joined(result.calls));
    check(result.failures.empty(), "nothing fails");
    // Duration, five seeks, the three HOME checks, Ended and the restart.
    check(result.passed == 11, "eleven checks pass, " + std::to_string(result.passed));
    check(result.logged("vodtest: all passed"), "the summary says all passed");
    check(result.logged("press HOME now"), "it asks for HOME");
    check(result.logged("released") && result.logged("acquired after 4.0 s away"), "the release and acquire are logged");
    check(result.logged("PASS clip: HOME: currentTime moved"), "playing comes back after HOME");
    check(result.logged("frame to audio 4.0 ms on average"), "the window lines carry the A/V offset");
    check(result.logged("first picture 4") && result.logged("ms after the load"), "the load's first picture time is logged");
}

void shortClip()
{
    printf("a 30 s clip whose duration is off the playlist's\n");
    Media::FakeBackend::Record record;
    SimBackend backend(30, record);
    auto result = run(backend, record, { { "short", "file:///short/stream.m3u8", 30.5, false } }, false);
    check(joined(result.calls) == "vod load file:///short/stream.m3u8 0, vod play, vod seek 0, vod seek 12, vod seek 29, vod play, vod unload",
        "35 and 60 get skipped past the duration: " + joined(result.calls));
    check(result.logged("seek to 35.0 s skipped") && result.logged("seek to 60.0 s skipped"), "the skips are logged");
    check(result.failures.size() == 1 && result.failures[0].find("duration 30.000 s") != std::string::npos,
        "only the duration fails");
    check(result.logged("vodtest: FAILED"), "the summary says it failed");
}

void badSeek()
{
    printf("a seek that lands 0.5 s off\n");
    Media::FakeBackend::Record record;
    SimBackend backend(70, record);
    backend.landings[12] = 12.5;
    auto result = run(backend, record, { { "clip", "file:///clip/stream.m3u8", 0, false } }, false);
    check(result.failures.size() == 1 && result.failures[0].find("seek to 12.0 s: playing at 12.5") != std::string::npos,
        "the seek to 12 fails and nothing else");
    check(result.logged("no playlist to sum"), "no playlist, no duration check");
}

void noHome()
{
    printf("HOME never pressed, then a second item that fails\n");
    Media::FakeBackend::Record record;
    SimBackend backend(70, record);
    auto result = run(backend, record, { { "first", "file:///a/stream.m3u8", 70, true }, { "second", "file:///b/stream.m3u8", 70, false } },
        false);
    check(result.failures.size() == 1 && result.failures[0] == "first: HOME: no release 60 s after asking", "HOME times out");
    check(joined(result.calls).find("vod seek 60, vod seek 69, vod play, vod unload, vod load file:///b/stream.m3u8 0")
            != std::string::npos,
        "the seeks go on after it and the second item runs");

    printf("an item that fails mid-play\n");
    Media::FakeBackend::Record failing;
    SimBackend broken(70, failing);
    broken.failAfter = 3;
    result = run(broken, failing, { { "broken", "file:///c/stream.m3u8", 70, false } }, false);
    check(result.failures.size() == 1 && result.failures[0].find("failed 3 s after the load: 0 made to fail") != std::string::npos,
        "the error is a fail");
    check(joined(result.calls) == "vod load file:///c/stream.m3u8 0, vod play, vod unload", "and the item ends there");

    printf("an item that fails at its first seek\n");
    Media::FakeBackend::Record seekFailing;
    SimBackend seekBroken(70, seekFailing);
    seekBroken.failAfter = 10.7;
    result = run(seekBroken, seekFailing, { { "broken", "file:///c/stream.m3u8", 70, false } }, false);
    check(result.failures.size() == 1 && result.failures[0].find("ms after the seek to 0.0 s from 9.9 s: 0 made to fail") != std::string::npos,
        "the error names the seek and where playing was");
}

} // namespace

int main()
{
    wholeRun();
    shortClip();
    badSeek();
    noHome();
    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
