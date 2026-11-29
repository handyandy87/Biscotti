// The image decoder thread's queue: the engine thread posts a frame decode, the decoder thread takes
// them in order and runs each with how long it waited. Then what the engine thread does with each
// decode that comes back, and the watch on told images that don't get drawn. Plain C++ with the
// clock and the locks passed in, so the Mac test drives it with std::thread.

#pragma once

#include <atomic>
#include <cstdint>
#include <deque>
#include <utility>
#include <vector>

namespace WebCore::ImageDecodePolicy {

// Frames of this many pixels or more decode on the decoder thread. Smaller ones, icons and most
// avatars, decode where they're drawn, since a hand-off costs a repaint and a frame's wait.
constexpr uint64_t smallestThreadedPixels = 100000;

inline bool decodesOnThread(uint64_t pixels)
{
    return pixels >= smallestThreadedPixels;
}

// What the engine thread does with a decode the thread hands back.
enum class Landing : uint8_t {
    // The image's work queue stopped or was made again, or the request isn't first in its line.
    Drop,
    // The frame goes to the image, which tells the clients waiting on a decode.
    Finish,
    // The decode came back empty after running on part of the data, and the rest has come since.
    // The image tells nobody about an empty frame, and a paint that came with the rest found this
    // decode still pending and asked for nothing, so the clients get told to paint again.
    FinishAndRedraw,
};

struct Landed {
    // The work queue and the image are the ones the decode was posted for.
    bool current { true };
    bool firstInLine { true };
    bool hasImage { true };
    bool allDataWhenPosted { true };
    bool allDataNow { true };
};

inline Landing land(const Landed& landed)
{
    if (!landed.current || !landed.firstInLine)
        return Landing::Drop;
    if (!landed.hasImage && !landed.allDataWhenPosted && landed.allDataNow)
        return Landing::FinishAndRedraw;
    return Landing::Finish;
}

// Images whose clients were told a decode finished, until one of them draws it. Whatever is
// still here a second later gets reported once. Engine thread only.
template<typename Key>
class DrawWatch {
public:
    static constexpr double patienceSeconds = 1;
    static constexpr size_t mostWatched = 64;

    // False when the watch is full and the key isn't in it.
    bool told(const Key& key, double now)
    {
        for (auto& entry : m_entries) {
            if (entry.key == key) {
                entry.told = now;
                return true;
            }
        }
        if (m_entries.size() >= mostWatched)
            return false;
        m_entries.push_back({ key, now });
        return true;
    }

    // True when the key was being watched.
    bool drawn(const Key& key)
    {
        for (size_t index = 0; index < m_entries.size(); ++index) {
            if (m_entries[index].key == key) {
                m_entries.erase(m_entries.begin() + index);
                return true;
            }
        }
        return false;
    }

    // Takes out and hands back each key told patienceSeconds or more ago, with how long ago.
    template<typename Report>
    void overdue(double now, Report&& report)
    {
        for (size_t index = 0; index < m_entries.size();) {
            double since = now - m_entries[index].told;
            if (since < patienceSeconds) {
                ++index;
                continue;
            }
            auto entry = std::move(m_entries[index]);
            m_entries.erase(m_entries.begin() + index);
            report(entry.key, since);
        }
    }

    bool empty() const { return m_entries.empty(); }
    size_t size() const { return m_entries.size(); }

private:
    struct Entry {
        Key key;
        double told { 0 };
    };
    std::vector<Entry> m_entries;
};

// Platform gives lock(), unlock(), waitWork() (releases the lock while it waits), signalWork(),
// sleepMilliseconds(n) and now() in seconds. Job is movable and callable with the seconds it waited.
template<typename Platform, typename Job>
class Queue {
public:
    struct Stopped {
        // Jobs that never ran, handed back so the caller destroys them on its own thread.
        std::vector<Job> dropped;
        // False when the running job was still going at the deadline.
        bool idle { true };
    };

    explicit Queue(Platform& platform)
        : m_platform(platform)
    {
    }

    // False after stop(), and the caller keeps the job. A job posted with a dropped flag leaves the
    // queue unrun at the next post once the flag is set, and is destroyed on the posting thread;
    // the flag has to live as long as the job, which holds what it's in.
    bool post(Job& job, const std::atomic<bool>* dropped = nullptr)
    {
        std::vector<Job> swept;
        m_platform.lock();
        if (m_stopped) {
            m_platform.unlock();
            return false;
        }
        for (auto entry = m_jobs.begin(); entry != m_jobs.end();) {
            if (entry->dropped && entry->dropped->load(std::memory_order_relaxed)) {
                swept.push_back(std::move(entry->job));
                entry = m_jobs.erase(entry);
            } else
                ++entry;
        }
        m_jobs.push_back({ std::move(job), m_platform.now(), dropped });
        m_platform.signalWork();
        m_platform.unlock();
        return true;
    }

    // The decoder thread's whole life, until stop().
    void run()
    {
        m_platform.lock();
        while (!m_stopped) {
            if (m_jobs.empty()) {
                m_platform.waitWork();
                continue;
            }
            auto entry = std::move(m_jobs.front());
            m_jobs.pop_front();
            m_running = true;
            m_platform.unlock();
            double waited = m_platform.now() - entry.posted;
            entry.job(waited);
            // The job goes before the lock, so what it holds never gets destroyed under it.
            { auto finished = std::move(entry); }
            m_platform.lock();
            m_running = false;
        }
        m_platform.unlock();
    }

    // No more jobs: the waiting ones come back, and the running one gets up to timeout to finish.
    Stopped stop(double timeoutSeconds)
    {
        Stopped stopped;
        m_platform.lock();
        m_stopped = true;
        for (auto& entry : m_jobs)
            stopped.dropped.push_back(std::move(entry.job));
        m_jobs.clear();
        m_platform.signalWork();
        double deadline = m_platform.now() + timeoutSeconds;
        while (m_running && m_platform.now() < deadline) {
            m_platform.unlock();
            m_platform.sleepMilliseconds(1);
            m_platform.lock();
        }
        stopped.idle = !m_running;
        m_platform.unlock();
        return stopped;
    }

    size_t waiting()
    {
        m_platform.lock();
        size_t count = m_jobs.size();
        m_platform.unlock();
        return count;
    }

private:
    struct Entry {
        Job job;
        double posted { 0 };
        const std::atomic<bool>* dropped { nullptr };
    };

    Platform& m_platform;
    std::deque<Entry> m_jobs;
    bool m_stopped { false };
    bool m_running { false };
};

} // namespace WebCore::ImageDecodePolicy
