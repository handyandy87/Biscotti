// vodtest's steps, apart from the console, so the Mac can check them against a fake backend. The
// app calls tick() once a frame, after it asked the backend for a picture, and the runner drives
// the backend through each item in turn:
//
//   load    load at 0 and play, time to the first picture, the duration against the playlist's
//           EXTINF sum, then 10 s of playing;
//   seek    to 0, 35, 12, 60 and a second before the end, each skipped past the duration: time to
//           the first picture after it, currentTime against the target once playing, 5 s after;
//   HOME    after the second seek of the first item, the tester presses HOME and comes back, and
//           currentTime, the pictures and the audio clock have to move again;
//   end     on to Ended, and play() after it has to start again near 0.
//
// Every 5 s of playing gets a line of what the screen got, in playertest's words, so the numbers
// compare. Each check is a pass or a fail, and the summary lists the fails.

#pragma once

#include "Backend.h"

#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace VodTest {

// What the screen got since the last call, FfmpegBackend::Counts in the backend's own terms.
struct Counts {
    unsigned shown { 0 };
    unsigned dropped { 0 };
    unsigned repeated { 0 };
    unsigned offsets { 0 };
    // Seconds between a new picture's time and the clock when it went up.
    double offsetTotal { 0 };
    double offsetWorst { 0 };
    unsigned underruns { 0 };
    // Pictures that came after a later one had gone up, the screen calls each picture stayed up for,
    // and the units left out of the decoder to catch up.
    unsigned outOfOrder { 0 };
    unsigned stays { 0 };
    unsigned stayTotal { 0 };
    unsigned stayWorst { 0 };
    unsigned catchUpSkips { 0 };
    bool clockRunning { false };
};

struct Item {
    std::string name;
    std::string url;
    // The sum of the playlist's EXTINFs, 0 when there's no playlist to sum.
    double playlistSeconds { 0 };
    // The item that asks for HOME.
    bool home { false };
};

class Runner {
public:
    struct Options {
        std::function<void(const std::string&)> log;
        std::function<Counts()> counts;
        // The line to put up on the screen, empty to take it down.
        std::function<void(const std::string&)> prompt;
    };

    // How close currentTime has to be to where a seek asked, in seconds.
    static constexpr double kClose = 0.1;
    // How long the load and each seek play, and the steps' own waits, in seconds.
    static constexpr double kLoadPlay = 10;
    static constexpr double kSeekPlay = 5;
    static constexpr double kWindow = 5;
    static constexpr double kPictureWait = 30;
    static constexpr double kHomeWait = 60;
    // After the end, how near 0 play() has to start again.
    static constexpr double kRestartNear = 1;

    Runner(Media::Backend&, std::vector<Item>, Options);

    // Once a frame, with the time in seconds. False once every item is done and the summary is out.
    bool tick(double now);
    // ProcUI's release and acquire, from whichever thread hears them.
    void released(double now);
    void acquired(double now);

    unsigned passed() const { return m_passed; }
    const std::vector<std::string>& failures() const { return m_failures; }

private:
    enum class Step {
        Start,
        LoadWait,
        LoadPlay,
        Seek,
        SeekWait,
        SeekPlay,
        HomeAsk,
        HomeAway,
        HomeBack,
        ToEnd,
        RestartWait,
        RestartPlay,
        Next,
        Done,
    };

    void enter(Step, double now);
    void check(bool ok, const char* format, ...) __attribute__((format(printf, 3, 4)));
    void line(const char* format, ...) __attribute__((format(printf, 2, 3)));
    void gather();
    void flushWindow(double now);
    void checkDuration(double duration);
    void summary();

    Media::Backend& m_backend;
    std::vector<Item> m_items;
    Options m_options;

    size_t m_item { 0 };
    Step m_step { Step::Start };
    double m_stepAt { 0 };
    std::string m_label;

    // The seeks for this item, a second before the end last, and the one under way.
    std::vector<double> m_targets;
    size_t m_target { 0 };
    unsigned m_seeksDone { 0 };
    bool m_homeDone { false };
    bool m_durationChecked { false };
    double m_duration { 0 };
    double m_time { 0 };
    // Since the step started: when it first played and where, and when the first picture went up.
    double m_playingAt { -1 };
    double m_landedAt { 0 };
    double m_pictureAt { -1 };
    double m_stepTime { 0 };

    // The shown pictures since the step's start, from the counts.
    unsigned m_stepShown { 0 };
    bool m_clockRunning { false };

    // The window that's filling for the next line.
    Counts m_window;
    double m_windowAt { 0 };
    double m_loadAt { 0 };

    // HOME as ProcUI tells it, from its own thread.
    std::mutex m_homeLock;
    bool m_released { false };
    bool m_acquired { false };
    double m_releasedAt { 0 };
    double m_acquiredAt { 0 };

    unsigned m_passed { 0 };
    std::vector<std::string> m_failures;
};

} // namespace VodTest
