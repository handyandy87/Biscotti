// Gapless between loads: an audio-only file's player that ends early, with its last seconds of
// sound decoded but not yet played, parks its output here when its load goes, and a thread here
// keeps writing that tail and keeping the output's clock. The next load whose sound has the same
// rate and layout takes the output over and writes after the tail, so the two play with no gap and
// no voice reopened. One output is parked at most. A parked output nobody takes closes once its
// tail has played and kGrace more has gone by.

#pragma once

#include "AudioOutput.h"
#include "Thread.h"
#include "audio/Layout.h"
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace Media {

class AudioHandoff {
public:
    static constexpr double kGrace = 1.0;

    struct Parked {
        std::unique_ptr<AudioOutput> output;
        // Interleaved samples not yet written to the output.
        std::vector<int16_t> tail;
    };

    static AudioHandoff& shared()
    {
        // Never destroyed, so no thread outlives it at exit; closeAll() ends what's parked first.
        static AudioHandoff* handoff = new AudioHandoff;
        return *handoff;
    }

    // Takes output, open at rate in layout, and the samples left to write after what it holds.
    // Anything parked before gets closed first.
    void park(std::unique_ptr<AudioOutput> output, uint32_t rate, const Audio::Layout& layout, std::vector<int16_t> tail)
    {
        std::lock_guard<std::mutex> control(m_control);
        closeLocked();
        std::lock_guard<std::mutex> locker(m_lock);
        m_output = std::move(output);
        m_rate = rate;
        m_layout = layout;
        m_tail = std::move(tail);
        m_tailDone = 0;
        m_stop = false;
        // Nothing moves an output's clock on without the thread, so it closes now.
        if (!m_thread.start(64 * 1024, [this] { care(); }, placed("AUDIO"), "Audio handoff")) {
            m_output->close();
            m_output.reset();
            m_tail.clear();
        }
    }

    // The parked output and what's left of its tail when they're at rate in layout, an empty
    // Parked otherwise.
    Parked adopt(uint32_t rate, const Audio::Layout& layout)
    {
        std::lock_guard<std::mutex> control(m_control);
        std::unique_lock<std::mutex> locker(m_lock);
        if (!m_output || m_rate != rate || m_layout != layout)
            return { };
        m_stop = true;
        m_wake.notify_all();
        locker.unlock();
        m_thread.join();
        locker.lock();
        Parked parked;
        parked.output = std::move(m_output);
        size_t channels = m_layout.count();
        if (channels && m_tailDone * channels < m_tail.size())
            parked.tail.assign(m_tail.begin() + m_tailDone * channels, m_tail.end());
        m_tail.clear();
        return parked;
    }

    // Closes what's parked, for a new park and for the app's exit before AX stops.
    void closeAll()
    {
        std::lock_guard<std::mutex> control(m_control);
        closeLocked();
    }

    bool parked()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_output != nullptr;
    }

private:
    AudioHandoff() = default;

    // With m_control held.
    void closeLocked()
    {
        std::unique_lock<std::mutex> locker(m_lock);
        m_stop = true;
        m_wake.notify_all();
        locker.unlock();
        m_thread.join();
        locker.lock();
        if (m_output)
            m_output->close();
        m_output.reset();
        m_tail.clear();
    }

    // Every 5 ms: write what fits of the tail and move the output's clock on, which zeroes what the
    // voices have played. Ends when adopt() or closeAll() asks, or closes the output itself once
    // the tail has played and kGrace has gone by.
    void care()
    {
        std::unique_lock<std::mutex> locker(m_lock);
        size_t channels = m_layout.count();
        auto drainedAt = std::chrono::steady_clock::time_point::max();
        m_output->play();
        while (!m_stop) {
            if (channels && m_tailDone * channels < m_tail.size())
                m_tailDone += m_output->write(m_tail.data() + m_tailDone * channels, m_tail.size() / channels - m_tailDone);
            m_output->played();
            // A voice AX took back holds the clock, so what's queued never plays.
            bool drained = m_output->lost() || ((!channels || m_tailDone * channels >= m_tail.size()) && !m_output->queued());
            auto now = std::chrono::steady_clock::now();
            if (!drained)
                drainedAt = std::chrono::steady_clock::time_point::max();
            else if (drainedAt == std::chrono::steady_clock::time_point::max())
                drainedAt = now;
            else if (now - drainedAt >= std::chrono::duration<double>(kGrace)) {
                m_output->close();
                m_output.reset();
                m_tail.clear();
                // The thread can't join itself, so the next park or closeAll() does.
                return;
            }
            m_wake.wait_for(locker, std::chrono::milliseconds(5));
        }
    }

    // Taken first by park(), adopt() and closeAll(), so only one of them joins the thread.
    std::mutex m_control;
    std::mutex m_lock;
    std::condition_variable m_wake;
    std::unique_ptr<AudioOutput> m_output;
    uint32_t m_rate { 0 };
    Audio::Layout m_layout;
    std::vector<int16_t> m_tail;
    size_t m_tailDone { 0 };
    bool m_stop { false };
    Thread m_thread;
};

} // namespace Media
