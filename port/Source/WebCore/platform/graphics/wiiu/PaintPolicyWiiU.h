// How a composite's tiles get painted: on the engine thread alone or with the paint workers. The
// tuner picks the faster way for each size of composite, the breaker keeps the workers off after
// they cost the player audio or pictures, and the job queue hands recorded tiles to the workers.
// storeRect puts a layer's damage in the backing store's pixels.
// Plain C++ with the clock, the locks and the player's health passed in, so the Mac test drives
// all three with a fake clock and std::thread.

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

namespace WebCore::PaintPolicy {

enum class Path : uint8_t { Inline, Threaded };

inline Path otherPath(Path path)
{
    return path == Path::Inline ? Path::Threaded : Path::Inline;
}

// Pieces are at most pieceSize square, and a tile or piece under smallestPiece pixels gets painted
// by the engine thread right away.
constexpr int pieceSize = 256;
constexpr uint64_t smallestPiece = 16384;

// Whether a tile of a threaded pass gets recorded in pieces for the workers or painted whole on the
// engine thread. A tile at a contents scale other than 1 goes in pieces only with scaled on.
inline bool tileInPieces(uint64_t pixels, float scale, bool scaled)
{
    return pixels >= smallestPiece && (scale == 1 || scaled);
}

// A rect in layer space as the backing store's pixels at scale: scaled first, then grown to whole
// pixels, so a rect that ends up under a pixel wide still covers the pixels it touches. Empty in,
// empty out.
struct StoreRect {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
};

inline StoreRect storeRect(float x, float y, float width, float height, float scale)
{
    if (!(width > 0) || !(height > 0) || !(scale > 0))
        return { };
    float left = std::floor(x * scale);
    float top = std::floor(y * scale);
    float right = std::ceil((x + width) * scale);
    float bottom = std::ceil((y + height) * scale);
    return { int(left), int(top), int(right - left), int(bottom - top) };
}

// A running average of ns a pixel for each path, per size class of composite. It takes the faster
// path, and every tenth composite of a class the other one, so a path that got faster gets seen
// again. Until both paths have a few composites in a class they take turns.
class Tuner {
public:
    static constexpr unsigned classes = 4;
    static constexpr unsigned exploreEvery = 10;
    static constexpr unsigned warmUp = 3;
    // Past the warm-up each composite moves the average an eighth of the way.
    static constexpr double weight = 1.0 / 8;

    // Under 64k px (a quarter tile), under 256k (a tile), under 1M, and past that.
    static unsigned sizeClass(uint64_t pixels)
    {
        if (pixels < 65536)
            return 0;
        if (pixels < 262144)
            return 1;
        if (pixels < 1048576)
            return 2;
        return 3;
    }

    Path choose(uint64_t pixels)
    {
        auto& size = m_classes[sizeClass(pixels)];
        auto& inlined = size.paths[0];
        auto& threaded = size.paths[1];
        if (inlined.samples < warmUp || threaded.samples < warmUp)
            return inlined.samples <= threaded.samples ? Path::Inline : Path::Threaded;
        Path faster = threaded.nsPerPixel < inlined.nsPerPixel ? Path::Threaded : Path::Inline;
        if (++size.sinceExplore >= exploreEvery) {
            size.sinceExplore = 0;
            return otherPath(faster);
        }
        return faster;
    }

    void record(Path path, uint64_t pixels, double seconds)
    {
        if (!pixels)
            return;
        auto& average = m_classes[sizeClass(pixels)].paths[index(path)];
        double sample = seconds * 1e9 / static_cast<double>(pixels);
        double step = std::max(weight, 1.0 / (average.samples + 1));
        average.nsPerPixel += (sample - average.nsPerPixel) * step;
        ++average.samples;
    }

    // 0 with no composites yet.
    double nsPerPixel(unsigned sizeClass, Path path) const { return m_classes[sizeClass].paths[index(path)].nsPerPixel; }
    unsigned samples(unsigned sizeClass, Path path) const { return m_classes[sizeClass].paths[index(path)].samples; }

    // What a paint of this many pixels should take by the faster path known, or by fallback ns a
    // pixel with nothing known.
    double estimateSeconds(uint64_t pixels, double fallback) const
    {
        auto& size = m_classes[sizeClass(pixels)];
        double best = 0;
        for (auto& average : size.paths) {
            if (average.samples && (!best || average.nsPerPixel < best))
                best = average.nsPerPixel;
        }
        return static_cast<double>(pixels) * (best ? best : fallback) / 1e9;
    }

private:
    struct Average {
        double nsPerPixel { 0 };
        unsigned samples { 0 };
    };
    struct SizeClass {
        Average paths[2];
        unsigned sinceExplore { 0 };
    };

    static unsigned index(Path path) { return path == Path::Inline ? 0 : 1; }

    SizeClass m_classes[classes];
};

// Watches the player's audio underruns and dropped pictures. The rate from when no composite had
// used the workers in the last 5 s is the baseline. Within 5 s after a composite that used them,
// more events than the baseline gives for 5 s (rounded up) trip it: the workers stay off for 30 s,
// then 60 s, doubling to 5 min on trips that follow. A trip 10 min or more after the last one
// starts over at 30 s. Events in the 5 s after a trip, and in a player's first 10 s, when its
// start-up drops come along with the first passes on the workers, count toward nothing.
class Breaker {
public:
    static constexpr double watchSeconds = 5;
    static constexpr double firstOffSeconds = 30;
    static constexpr double longestOffSeconds = 300;
    static constexpr double forgiveSeconds = 600;
    // Less baseline than this counts as no events at all, and a player trips nothing this long
    // after it starts playing.
    static constexpr double shortestBaseline = 10;

    struct Trip {
        double seconds { 0 };
        uint32_t underruns { 0 };
        uint32_t drops { 0 };
    };

    // With the player's counts since the app started, at every composite and between them. A drop
    // in a count (a new player) counts as no events.
    std::optional<Trip> observe(double now, bool playing, uint32_t underruns, uint32_t drops)
    {
        if (!m_started) {
            m_started = true;
            m_lastTime = now;
            m_lastUnderruns = underruns;
            m_lastDrops = drops;
            return std::nullopt;
        }
        uint32_t newUnderruns = underruns >= m_lastUnderruns ? underruns - m_lastUnderruns : 0;
        uint32_t newDrops = drops >= m_lastDrops ? drops - m_lastDrops : 0;
        double elapsed = std::max(0.0, now - m_lastTime);
        m_lastTime = now;
        m_lastUnderruns = underruns;
        m_lastDrops = drops;
        if (playing && !m_playing)
            m_playingSince = now;
        m_playing = playing;
        if (playing && now - m_playingSince < shortestBaseline)
            return std::nullopt;

        bool exposed = m_used && now - m_lastUse <= watchSeconds;
        if (!exposed) {
            if (now >= m_quietFrom && playing) {
                m_baseEvents += newUnderruns + newDrops;
                m_baseSeconds += elapsed;
            }
            return std::nullopt;
        }
        if (newUnderruns || newDrops)
            remember(now, newUnderruns, newDrops);
        uint32_t windowUnderruns = 0;
        uint32_t windowDrops = 0;
        for (unsigned i = 0; i < m_eventCount; ++i) {
            auto& event = m_events[i];
            if (now - event.time <= watchSeconds) {
                windowUnderruns += event.underruns;
                windowDrops += event.drops;
            }
        }
        double expected = std::ceil(baselineRate() * watchSeconds);
        if (windowUnderruns + windowDrops <= expected)
            return std::nullopt;

        if (m_tripped && now - m_lastTrip >= forgiveSeconds)
            m_nextOff = firstOffSeconds;
        Trip trip { m_nextOff, windowUnderruns, windowDrops };
        m_offUntil = now + m_nextOff;
        m_nextOff = std::min(m_nextOff * 2, longestOffSeconds);
        m_tripped = true;
        m_lastTrip = now;
        m_used = false;
        m_eventCount = 0;
        m_quietFrom = now + watchSeconds;
        ++m_trips;
        return trip;
    }

    // A composite had the workers paint.
    void usedWorkers(double now)
    {
        m_used = true;
        m_lastUse = now;
        m_quietFrom = now + watchSeconds;
    }

    bool allowed(double now) const { return now >= m_offUntil; }
    double offUntil() const { return m_offUntil; }
    unsigned trips() const { return m_trips; }
    // Events a second while the workers had nothing to do with it.
    double baselineRate() const { return m_baseSeconds >= shortestBaseline ? m_baseEvents / m_baseSeconds : 0; }

private:
    struct Event {
        double time { 0 };
        uint32_t underruns { 0 };
        uint32_t drops { 0 };
    };
    static constexpr unsigned eventsKept = 32;

    void remember(double now, uint32_t underruns, uint32_t drops)
    {
        // Out of room, the oldest go.
        unsigned kept = 0;
        for (unsigned i = 0; i < m_eventCount; ++i) {
            if (now - m_events[i].time <= watchSeconds)
                m_events[kept++] = m_events[i];
        }
        if (kept == eventsKept) {
            std::copy(m_events + 1, m_events + kept, m_events);
            --kept;
        }
        m_events[kept++] = { now, underruns, drops };
        m_eventCount = kept;
    }

    bool m_started { false };
    double m_lastTime { 0 };
    uint32_t m_lastUnderruns { 0 };
    uint32_t m_lastDrops { 0 };
    bool m_playing { false };
    double m_playingSince { 0 };
    bool m_used { false };
    double m_lastUse { 0 };
    double m_quietFrom { -1e30 };
    double m_baseEvents { 0 };
    double m_baseSeconds { 0 };
    Event m_events[eventsKept];
    unsigned m_eventCount { 0 };
    double m_offUntil { 0 };
    double m_nextOff { firstOffSeconds };
    bool m_tripped { false };
    double m_lastTrip { 0 };
    unsigned m_trips { 0 };
};

// One composite's jobs for the workers, which the engine thread records and posts, then takes the
// ones nobody started and waits for the rest. Platform gives the lock and two conditions (work
// for the workers, done for the engine thread and a park), a millisecond sleep, the clock in
// seconds and whether the player is running low. Everything here is under the lock but the job
// itself and the sleeps.
template<typename Platform>
class JobQueue {
public:
    static constexpr unsigned capacity = 1024;
    static constexpr unsigned maxWorkers = 2;
    static constexpr unsigned engine = ~0u;
    // A worker holds off this long while the player runs low, then goes ahead only once the engine
    // thread waits on the join.
    static constexpr unsigned holdOffMilliseconds = 8;

    using Run = void (*)(void* context, unsigned worker);
    struct Job {
        Run run { nullptr };
        void* context { nullptr };
    };

    struct Joined {
        unsigned jobs { 0 };
        unsigned onWorkers { 0 };
        double joinWait { 0 };
        unsigned heldOffMilliseconds { 0 };
    };

    explicit JobQueue(Platform& platform)
        : m_platform(platform)
    {
    }

    // Starts a composite's list, which workers first to first + workers - 1 may take jobs from.
    void begin(unsigned workers, unsigned first = 0)
    {
        m_platform.lock();
        m_first = std::min(first, maxWorkers);
        m_workers = std::min(workers, maxWorkers - m_first);
        m_posted = m_claimed = m_finished = m_onWorkers = m_heldOff = 0;
        m_platform.unlock();
    }

    // False when the list is full, and the caller runs it.
    bool post(Job job)
    {
        m_platform.lock();
        if (m_posted == capacity) {
            m_platform.unlock();
            return false;
        }
        m_jobs[m_posted++] = job;
        m_platform.signalWork();
        m_platform.unlock();
        return true;
    }

    Joined join()
    {
        m_platform.lock();
        m_engineWaiting = true;
        while (m_claimed < m_posted) {
            Job job = m_jobs[m_claimed++];
            m_platform.unlock();
            job.run(job.context, engine);
            m_platform.lock();
            ++m_finished;
        }
        double start = m_platform.now();
        while (m_finished < m_posted)
            m_platform.waitDone();
        Joined joined { m_posted, m_onWorkers, m_platform.now() - start, m_heldOff };
        m_engineWaiting = false;
        m_workers = m_first = 0;
        m_posted = m_claimed = m_finished = m_onWorkers = m_heldOff = 0;
        m_platform.unlock();
        return joined;
    }

    // A worker thread's whole life, until quit().
    void run(unsigned index)
    {
        m_platform.lock();
        while (!m_quit) {
            if (m_parking) {
                if (!m_parked[index]) {
                    m_parked[index] = true;
                    m_platform.signalDone();
                }
                m_platform.waitWork();
                continue;
            }
            m_parked[index] = false;
            if (!canTake(index)) {
                m_platform.waitWork();
                continue;
            }
            m_platform.unlock();
            bool go = holdOff(index);
            m_platform.lock();
            if (!go || m_quit || m_parking || !canTake(index))
                continue;
            Job job = m_jobs[m_claimed++];
            m_platform.unlock();
            job.run(job.context, index);
            m_platform.lock();
            ++m_onWorkers;
            if (++m_finished == m_posted)
                m_platform.signalDone();
        }
        m_platform.unlock();
    }

    // Each worker finishes the job it's on and stops. Waits up to timeout ms for them all.
    bool park(unsigned threads, unsigned timeoutMilliseconds)
    {
        m_platform.lock();
        m_parking = true;
        m_platform.signalWork();
        m_platform.unlock();
        for (unsigned waited = 0;; ++waited) {
            m_platform.lock();
            unsigned parked = 0;
            for (unsigned i = 0; i < threads && i < maxWorkers; ++i)
                parked += m_parked[i];
            m_platform.unlock();
            if (parked >= std::min(threads, maxWorkers))
                return true;
            if (waited >= timeoutMilliseconds)
                return false;
            m_platform.sleepMilliseconds(1);
        }
    }

    void unpark()
    {
        m_platform.lock();
        m_parking = false;
        m_platform.signalWork();
        m_platform.unlock();
    }

    void quit()
    {
        m_platform.lock();
        m_quit = true;
        m_platform.signalWork();
        m_platform.unlock();
    }

    bool parking()
    {
        m_platform.lock();
        bool parking = m_parking;
        m_platform.unlock();
        return parking;
    }

private:
    bool canTake(unsigned index) const { return index >= m_first && index - m_first < m_workers && m_claimed < m_posted; }

    // While the player runs low, a millisecond at a time. False when there's nothing left to take.
    bool holdOff(unsigned index)
    {
        for (unsigned waited = 0; m_platform.healthLow(); ++waited) {
            m_platform.lock();
            bool stop = m_quit || m_parking || !canTake(index);
            bool engineWaiting = m_engineWaiting;
            if (!stop && !(waited >= holdOffMilliseconds && engineWaiting))
                ++m_heldOff;
            m_platform.unlock();
            if (stop)
                return false;
            if (waited >= holdOffMilliseconds && engineWaiting)
                return true;
            m_platform.sleepMilliseconds(1);
        }
        return true;
    }

    Platform& m_platform;
    Job m_jobs[capacity];
    unsigned m_first { 0 };
    unsigned m_workers { 0 };
    unsigned m_posted { 0 };
    unsigned m_claimed { 0 };
    unsigned m_finished { 0 };
    unsigned m_onWorkers { 0 };
    unsigned m_heldOff { 0 };
    bool m_engineWaiting { false };
    bool m_parking { false };
    bool m_parked[maxWorkers] { };
    bool m_quit { false };
};

} // namespace WebCore::PaintPolicy
