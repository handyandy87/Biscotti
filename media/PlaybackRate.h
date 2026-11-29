// Playing at a playbackRate other than 1: the rates an element gets, where the audio output's
// frames sit in the stream's time when the rate changes as they go, the resampler that plays the
// sound faster or slower, and the most a video plays at, from its size and from what the decoder
// keeps up with.
//
// The sound is resampled, so a rate other than 1 moves the pitch with it, like a tape played
// fast. The clock stays the audio's: the pictures follow it, so they come at the rate too.

#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace Media {

constexpr double kSlowestRate = 0.5;
constexpr double kFastestRate = 2.0;

// The rate below x on a quarter step, for a cap the speed menu's choices land on.
inline double quarterBelow(double x)
{
    return std::floor(x * 4 + 1e-9) / 4;
}

// What plays for a rate the page asked for, with cap the most this media plays at, 0 for media
// that plays every rate at 1. A rate that isn't a number, or 0 and below, plays at 1.
inline double rateToPlay(double asked, double cap)
{
    if (!(asked > 0) || !(cap > 0))
        asked = 1;
    return std::clamp(asked, kSlowestRate, std::max(cap, 1.0));
}

// The most a video of this size and frame rate plays at, with mostPixels the pixels a second the
// decoder keeps up with: 1080p30 is 1, 720p60 1.25, 720p30 and below 2. 2 when the size or the
// frame rate isn't known yet, or with no limit.
inline double pixelCap(unsigned width, unsigned height, double fps, double mostPixels)
{
    double pixels = static_cast<double>(width) * height * fps;
    if (!(pixels > 0) || !(mostPixels > 0))
        return kFastestRate;
    return std::clamp(quarterBelow(mostPixels / pixels), 1.0, kFastestRate);
}

// Where the output's frames are in the stream's seconds. Each mark says the frames from there on
// play at a rate, so a frame's time is its mark's time plus the frames since, times the rate.
class RateTimeline {
public:
    // Frame frame plays at time, and the frames from it at rate, on an output of sampleRate.
    void reset(uint64_t frame, double time, double rate, uint32_t sampleRate)
    {
        m_marks.clear();
        m_marks.push_back({ frame, time, rate });
        m_sampleRate = sampleRate;
    }

    bool valid() const { return !m_marks.empty() && m_sampleRate; }

    // The frames from frame on play at rate. A frame before the last mark keeps the rate it had.
    void mark(uint64_t frame, double rate)
    {
        if (!valid() || rateAt(frame) == rate)
            return;
        double time = timeAt(frame);
        while (m_marks.size() > 1 && m_marks.back().frame >= frame)
            m_marks.pop_back();
        if (m_marks.back().frame >= frame)
            m_marks.back() = { frame, time, rate };
        else
            m_marks.push_back({ frame, time, rate });
    }

    double timeAt(uint64_t frame) const
    {
        if (!valid())
            return 0;
        const Mark& at = find(frame);
        double frames = frame >= at.frame ? static_cast<double>(frame - at.frame) : -static_cast<double>(at.frame - frame);
        return at.time + frames / m_sampleRate * at.rate;
    }

    double rateAt(uint64_t frame) const { return valid() ? find(frame).rate : 1; }

    // Frames before played won't be asked for again, so the marks before its own go.
    void forget(uint64_t played)
    {
        size_t drop = 0;
        while (drop + 1 < m_marks.size() && m_marks[drop + 1].frame <= played)
            ++drop;
        m_marks.erase(m_marks.begin(), m_marks.begin() + drop);
    }

    size_t marks() const { return m_marks.size(); }

private:
    struct Mark {
        uint64_t frame { 0 };
        double time { 0 };
        double rate { 1 };
    };

    const Mark& find(uint64_t frame) const
    {
        size_t index = m_marks.size() - 1;
        while (index > 0 && m_marks[index].frame > frame)
            --index;
        return m_marks[index];
    }

    std::vector<Mark> m_marks;
    uint32_t m_sampleRate { 0 };
};

// Interleaved 16-bit sound played at a rate: rate 2 gives half the frames, 0.5 twice as many,
// each one a straight line between the two frames it falls between. It carries its place from one
// call to the next, so frames split over calls come out as if they came in one. At rate 1 with
// nothing carried over, the frames go through untouched.
class RateResampler {
public:
    void reset()
    {
        m_position = 0;
        m_last.clear();
    }

    void run(const int16_t* in, size_t frames, uint32_t channels, double rate, std::vector<int16_t>& out)
    {
        if (!frames || !channels)
            return;
        if (m_last.size() != channels) {
            m_last.clear();
            m_position = std::max(m_position, 0.0);
        }
        if (rate == 1) {
            // Back to 1: the place snaps to the nearest frame, so the sound goes through untouched
            // from there.
            double snapped = std::round(m_position);
            if (snapped < 0 && !m_last.empty())
                out.insert(out.end(), m_last.begin(), m_last.end());
            size_t from = static_cast<size_t>(std::max(snapped, 0.0));
            if (from < frames)
                out.insert(out.end(), in + from * channels, in + frames * channels);
            m_position = std::max(snapped - static_cast<double>(frames), 0.0);
            m_last.assign(in + (frames - 1) * channels, in + frames * channels);
            return;
        }
        // Frame -1 is the last one of the call before, while there is one.
        double last = static_cast<double>(frames) - 1;
        double position = m_position;
        while (position < last) {
            double floorAt = std::floor(position);
            long index = static_cast<long>(floorAt);
            double weight = position - floorAt;
            const int16_t* a = index < 0 ? m_last.data() : in + index * channels;
            const int16_t* b = in + (index + 1) * channels;
            for (uint32_t channel = 0; channel < channels; ++channel) {
                double value = a[channel] + (b[channel] - a[channel]) * weight;
                out.push_back(static_cast<int16_t>(std::lrint(std::clamp(value, -32768.0, 32767.0))));
            }
            position += rate;
        }
        m_position = position - static_cast<double>(frames);
        m_last.assign(in + (frames - 1) * channels, in + frames * channels);
    }

private:
    double m_position { 0 };
    std::vector<int16_t> m_last;
};

// A video's pictures a second, from the times of its first units, in any order.
class FrameRate {
public:
    static constexpr unsigned kUnits = 30;

    void reset() { *this = FrameRate(); }

    void unit(double time)
    {
        if (m_units >= kUnits)
            return;
        m_first = m_units ? std::min(m_first, time) : time;
        m_last = m_units ? std::max(m_last, time) : time;
        ++m_units;
    }

    // 0 until kUnits have come over at least a fifth of a second.
    double fps() const
    {
        if (m_units < kUnits || m_last - m_first < 0.2)
            return 0;
        return (m_units - 1) / (m_last - m_first);
    }

private:
    unsigned m_units { 0 };
    double m_first { 0 };
    double m_last { 0 };
};

// The most a video plays at, from what the decoder keeps up with. Over each stretch of kWindow
// seconds of steady play past rate 1, the pictures the decoder put out are counted against the ones
// the clock went through. Under kKeptUp of them and the cap drops to the quarter step below the
// rate times that share, never under 1. It only goes down, until reset() for the next load.
class DecodeCap {
public:
    static constexpr double kWindow = 3;
    static constexpr double kKeptUp = 0.9;

    void reset() { *this = DecodeCap(); }

    // A picture came out of the decoder.
    void picture() { ++m_pictures; }

    // A look at the clock: wall seconds, the clock's stream seconds, whether it played steadily
    // since the last look, the rate it plays at and the video's pictures a second. True when the
    // cap went down.
    bool look(double wall, double clock, bool steady, double rate, double fps)
    {
        if (!steady || rate <= 1 || fps <= 0) {
            m_started = false;
            return false;
        }
        if (!m_started || rate != m_rate) {
            m_started = true;
            m_wall = wall;
            m_clock = clock;
            m_from = m_pictures;
            m_rate = rate;
            return false;
        }
        if (wall - m_wall < kWindow)
            return false;
        double needed = (clock - m_clock) * fps;
        double got = static_cast<double>(m_pictures - m_from);
        m_started = false;
        if (needed < 1)
            return false;
        m_share = got / needed;
        if (m_share >= kKeptUp)
            return false;
        double cap = std::max(1.0, quarterBelow(rate * m_share));
        if (cap >= m_cap)
            return false;
        m_cap = cap;
        return true;
    }

    double cap() const { return m_cap; }
    // The share of the pictures needed that the last full stretch got.
    double share() const { return m_share; }

private:
    double m_cap { kFastestRate };
    double m_share { 1 };
    uint64_t m_pictures { 0 };
    bool m_started { false };
    double m_wall { 0 };
    double m_clock { 0 };
    uint64_t m_from { 0 };
    double m_rate { 1 };
};

} // namespace Media
