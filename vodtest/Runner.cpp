#include "Runner.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <iterator>

namespace VodTest {

namespace {

using State = Biscotti::Player::State;

// Where the seeks go, in order, before the one a second before the end.
constexpr double kSeeks[] = { 0, 35, 12, 60 };
// The seek HOME comes after, counting from 1.
constexpr unsigned kHomeAfter = 2;
// How long playing goes on after play() at the end, and how far currentTime has to move in the
// kSeekPlay seconds after HOME for playing to count as back.
constexpr double kRestartPlay = 3;
constexpr double kHomeMoved = 2.5;
// Past the time left to play, how long the run to the end waits for Ended.
constexpr double kEndSlack = 30;

std::string format(const char* format, va_list args)
{
    char buffer[512];
    vsnprintf(buffer, sizeof(buffer), format, args);
    return buffer;
}

} // namespace

Runner::Runner(Media::Backend& backend, std::vector<Item> items, Options options)
    : m_backend(backend)
    , m_items(std::move(items))
    , m_options(std::move(options))
{
}

void Runner::line(const char* text, ...)
{
    va_list args;
    va_start(args, text);
    std::string out = format(text, args);
    va_end(args);
    if (m_options.log)
        m_options.log(out);
}

void Runner::check(bool ok, const char* text, ...)
{
    va_list args;
    va_start(args, text);
    std::string what = format(text, args);
    va_end(args);
    std::string name = m_item < m_items.size() ? m_items[m_item].name : "";
    line("%s %s: %s", ok ? "PASS" : "FAIL", name.c_str(), what.c_str());
    if (ok)
        ++m_passed;
    else
        m_failures.push_back(name + ": " + what);
}

void Runner::released(double now)
{
    std::lock_guard<std::mutex> locker(m_homeLock);
    m_released = true;
    m_releasedAt = now;
}

void Runner::acquired(double now)
{
    std::lock_guard<std::mutex> locker(m_homeLock);
    m_acquired = true;
    m_acquiredAt = now;
}

void Runner::gather()
{
    if (!m_options.counts)
        return;
    Counts counts = m_options.counts();
    m_window.shown += counts.shown;
    m_window.dropped += counts.dropped;
    m_window.repeated += counts.repeated;
    m_window.offsets += counts.offsets;
    m_window.offsetTotal += counts.offsetTotal;
    m_window.offsetWorst = std::max(m_window.offsetWorst, counts.offsetWorst);
    m_window.underruns += counts.underruns;
    m_window.outOfOrder += counts.outOfOrder;
    m_window.stays += counts.stays;
    m_window.stayTotal += counts.stayTotal;
    m_window.stayWorst = std::max(m_window.stayWorst, counts.stayWorst);
    m_window.catchUpSkips += counts.catchUpSkips;
    m_stepShown += counts.shown;
    m_clockRunning = counts.clockRunning;
}

// playertest's words for the same numbers, with the item, the seconds since its load and where
// playing is.
void Runner::flushWindow(double now)
{
    if (now > m_windowAt && m_step != Step::Start && m_step != Step::Done) {
        line("     %s, %.0f s, at %.1f s: %u shown, %u dropped, %u repeated, frame to audio %.1f ms on average, %.1f at worst, "
             "%u audio underruns, %u out of order, stays %.2f on average and %u at longest, %u left out to catch up",
            m_items[m_item].name.c_str(), now - m_loadAt, m_time, m_window.shown, m_window.dropped, m_window.repeated,
            m_window.offsets ? m_window.offsetTotal / m_window.offsets * 1000 : 0.0, m_window.offsetWorst * 1000,
            m_window.underruns, m_window.outOfOrder, m_window.stays ? static_cast<double>(m_window.stayTotal) / m_window.stays : 0.0,
            m_window.stayWorst, m_window.catchUpSkips);
    }
    m_window = Counts();
    m_windowAt = now;
}

void Runner::checkDuration(double duration)
{
    m_durationChecked = true;
    double sum = m_items[m_item].playlistSeconds;
    if (sum > 0)
        check(std::fabs(duration - sum) < 0.001, "duration %.3f s, the playlist's EXTINFs sum to %.3f s", duration, sum);
    else
        line("     %s: duration %.3f s, no playlist to sum", m_items[m_item].name.c_str(), duration);
}

void Runner::enter(Step step, double now)
{
    m_step = step;
    m_stepAt = now;
    m_stepShown = 0;
    m_playingAt = -1;
    m_pictureAt = -1;
    m_stepTime = m_time;
}

bool Runner::tick(double now)
{
    if (m_step == Step::Done)
        return false;
    if (m_items.empty()) {
        summary();
        m_step = Step::Done;
        return false;
    }
    gather();
    auto status = m_backend.status();
    m_time = status.currentTime;
    if (status.duration > 0 && std::isfinite(status.duration))
        m_duration = status.duration;
    if (now - m_windowAt >= kWindow)
        flushWindow(now);

    if (status.state == State::Error && m_step != Step::Start && m_step != Step::Next) {
        // Which seek it came in, and where playing was when that seek went out.
        char during[96] = "";
        if (m_step == Step::SeekWait && m_target < m_targets.size())
            snprintf(during, sizeof(during), ", %.0f ms after the seek to %.1f s from %.1f s", (now - m_stepAt) * 1000,
                m_targets[m_target], m_stepTime);
        else if (m_step == Step::SeekPlay && m_target < m_targets.size())
            snprintf(during, sizeof(during), ", %.1f s into playing after the seek to %.1f s", now - m_stepAt, m_targets[m_target]);
        check(false, "failed %.0f s after the load%s: %d %s", now - m_loadAt, during, status.error.status, status.error.message.c_str());
        enter(Step::Next, now);
    }

    switch (m_step) {
    case Step::Start: {
        auto& item = m_items[m_item];
        line("%s: loading", item.name.c_str());
        m_targets.clear();
        m_target = 0;
        m_seeksDone = 0;
        m_durationChecked = false;
        m_duration = 0;
        m_time = 0;
        m_loadAt = now;
        gather();
        m_window = Counts();
        m_windowAt = now;
        m_backend.load(item.url, 0);
        m_backend.play();
        enter(Step::LoadWait, now);
        break;
    }
    case Step::LoadWait:
        if (m_stepShown) {
            line("     %s: first picture %.0f ms after the load", m_items[m_item].name.c_str(), (now - m_stepAt) * 1000);
            enter(Step::LoadPlay, now);
        } else if (now - m_stepAt >= kPictureWait) {
            check(false, "no picture %.0f s after the load", kPictureWait);
            enter(Step::Next, now);
        }
        break;
    case Step::LoadPlay:
        if (!m_durationChecked && m_duration > 0)
            checkDuration(m_duration);
        if (now - m_stepAt >= kLoadPlay || status.state == State::Ended) {
            if (!m_durationChecked)
                checkDuration(m_duration);
            m_targets.assign(std::begin(kSeeks), std::end(kSeeks));
            m_targets.push_back(m_duration - 1);
            enter(Step::Seek, now);
        }
        break;
    case Step::Seek:
        while (m_target < m_targets.size()) {
            double target = m_targets[m_target];
            if (target >= 0 && target < m_duration)
                break;
            line("     %s: seek to %.1f s skipped, past the %.1f s duration", m_items[m_item].name.c_str(), target, m_duration);
            ++m_target;
        }
        if (m_target == m_targets.size()) {
            enter(Step::ToEnd, now);
            break;
        }
        flushWindow(now);
        // play() at the end starts over from 0, so it goes first.
        if (status.paused || status.state == State::Ended)
            m_backend.play();
        gather();
        m_stepShown = 0;
        m_backend.seek(m_targets[m_target]);
        line("     %s: seek to %.1f s", m_items[m_item].name.c_str(), m_targets[m_target]);
        enter(Step::SeekWait, now);
        break;
    case Step::SeekWait: {
        double target = m_targets[m_target];
        if (m_playingAt < 0 && (status.state == State::Playing || status.state == State::Ended)) {
            m_playingAt = now;
            m_landedAt = status.currentTime;
        }
        if (m_pictureAt < 0 && m_stepShown)
            m_pictureAt = now;
        if (m_playingAt >= 0 && m_pictureAt >= 0) {
            check(std::fabs(m_landedAt - target) <= kClose,
                "seek to %.1f s: playing at %.3f s, %.3f off, first picture %.0f ms after the seek", target, m_landedAt,
                std::fabs(m_landedAt - target), (m_pictureAt - m_stepAt) * 1000);
            ++m_seeksDone;
            enter(Step::SeekPlay, now);
        } else if (now - m_stepAt >= kPictureWait) {
            check(false, "seek to %.1f s: %s %.0f s after the seek", target,
                m_playingAt < 0 ? (m_pictureAt < 0 ? "not playing and no picture" : "a picture but not playing")
                                : "playing but no picture",
                kPictureWait);
            ++m_seeksDone;
            ++m_target;
            enter(Step::Seek, now);
        }
        break;
    }
    case Step::SeekPlay:
        if (now - m_stepAt >= kSeekPlay || (status.state == State::Ended && m_target + 1 == m_targets.size())) {
            ++m_target;
            if (m_items[m_item].home && !m_homeDone && m_seeksDone == kHomeAfter) {
                {
                    std::lock_guard<std::mutex> locker(m_homeLock);
                    m_released = m_acquired = false;
                }
                line("     press HOME now, then close the HOME menu to come back");
                if (m_options.prompt)
                    m_options.prompt("Press HOME now, then close the HOME menu to come back.");
                enter(Step::HomeAsk, now);
            } else
                enter(Step::Seek, now);
        }
        break;
    case Step::HomeAsk:
        {
            std::lock_guard<std::mutex> locker(m_homeLock);
            if (m_released) {
                line("     %s: released %.1f s after asking, at %.1f s", m_items[m_item].name.c_str(), m_releasedAt - m_stepAt,
                    m_time);
                flushWindow(now);
                m_step = Step::HomeAway;
                break;
            }
        }
        if (now - m_stepAt >= kHomeWait) {
            m_homeDone = true;
            if (m_options.prompt)
                m_options.prompt("");
            check(false, "HOME: no release %.0f s after asking", kHomeWait);
            enter(Step::Seek, now);
        }
        break;
    case Step::HomeAway: {
        double away = 0;
        {
            std::lock_guard<std::mutex> locker(m_homeLock);
            if (!m_acquired)
                break;
            away = m_acquiredAt - m_releasedAt;
        }
        m_homeDone = true;
        if (m_options.prompt)
            m_options.prompt("");
        line("     %s: acquired after %.1f s away, at %.1f s", m_items[m_item].name.c_str(), away, m_time);
        flushWindow(now);
        enter(Step::HomeBack, now);
        break;
    }
    case Step::HomeBack:
        if (now - m_stepAt >= kSeekPlay) {
            double moved = m_time - m_stepTime;
            check(moved >= kHomeMoved, "HOME: currentTime moved %.2f s in the %.0f s after coming back", moved, kSeekPlay);
            check(m_stepShown > 0, "HOME: %u pictures went up after coming back", m_stepShown);
            check(m_clockRunning, "HOME: the audio clock is %s", m_clockRunning ? "running" : "stopped");
            enter(Step::Seek, now);
        }
        break;
    case Step::ToEnd:
        if (status.state == State::Ended) {
            check(std::fabs(status.currentTime - m_duration) < 0.001, "Ended at %.3f s of %.3f, %.1f s after the last step",
                status.currentTime, m_duration, now - m_stepAt);
            flushWindow(now);
            m_backend.play();
            enter(Step::RestartWait, now);
        } else if (now - m_stepAt >= std::max(m_duration - m_stepTime, 0.0) + kEndSlack) {
            check(false, "no Ended %.0f s on, at %.3f s of %.3f", now - m_stepAt, status.currentTime, m_duration);
            enter(Step::Next, now);
        }
        break;
    case Step::RestartWait:
        if (m_playingAt < 0 && status.state == State::Playing) {
            m_playingAt = now;
            m_landedAt = status.currentTime;
        }
        if (m_pictureAt < 0 && m_stepShown)
            m_pictureAt = now;
        if (m_playingAt >= 0 && m_pictureAt >= 0) {
            check(m_landedAt < kRestartNear, "play() after Ended: playing at %.3f s, first picture %.0f ms after", m_landedAt,
                (m_pictureAt - m_stepAt) * 1000);
            enter(Step::RestartPlay, now);
        } else if (now - m_stepAt >= kPictureWait) {
            check(false, "play() after Ended: %s %.0f s on", m_playingAt < 0 ? "not playing" : "no picture", kPictureWait);
            enter(Step::Next, now);
        }
        break;
    case Step::RestartPlay:
        if (now - m_stepAt >= kRestartPlay)
            enter(Step::Next, now);
        break;
    case Step::Next:
        flushWindow(now);
        m_backend.unload();
        line("%s: done", m_items[m_item].name.c_str());
        if (++m_item < m_items.size())
            enter(Step::Start, now);
        else {
            summary();
            enter(Step::Done, now);
            return false;
        }
        break;
    case Step::Done:
        return false;
    }
    return true;
}

void Runner::summary()
{
    line("summary: %u passed, %zu failed", m_passed, m_failures.size());
    for (auto& failure : m_failures)
        line("  FAIL %s", failure.c_str());
    line(m_failures.empty() && m_passed ? "vodtest: all passed" : "vodtest: FAILED");
}

} // namespace VodTest
