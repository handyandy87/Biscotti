// Where a page's Web Audio graph gets an element's decoded audio. The backend's audio thread writes
// what it hands its AudioOutput, at the output's own frame positions, and says how far AX has played
// of it. The graph's render thread reads at the played position plus how far ahead of AX its own
// output runs, so what the graph plays lines up with the element's pictures.
//
// One writer and one reader, each on a thread of its own, and neither waits for the other. The
// writer drops what doesn't fit rather than write over what the reader hasn't read, and the reader
// gets silence for it. Header only, so WebCore reads it without linking the app's media code.

#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace Media {

class AudioTap {
public:
    // Frames the ring holds: past AudioOutput's ring at 48 kHz, since the writer runs that far ahead
    // of what plays. Every frame takes two floats, whatever the channels.
    static constexpr uint64_t kFrames = 32768;
    // How far the reader's position can drift from where it should be before it waits or jumps.
    static constexpr double kSlack = 0.03;

    AudioTap()
        : m_ring(kFrames * 2)
    {
    }

    AudioTap(const AudioTap&) = delete;
    AudioTap& operator=(const AudioTap&) = delete;

    // The writer's side.

    // A new output, whose frame 0 comes after everything written so far. What's still unread from
    // before goes unread.
    void restart()
    {
        uint64_t end = m_writePos.load(std::memory_order_relaxed);
        m_base = end;
        m_played.store(end, std::memory_order_relaxed);
        m_restartAt.store(end, std::memory_order_release);
    }

    // frames of interleaved samples in channels (1 or 2) at rate, for the output's frame at, scaled
    // by gain. A position past the last write gets silence in between, and one before it has the
    // frames already written left out.
    void write(uint64_t at, const int16_t* samples, size_t frames, uint32_t rate, uint32_t channels, float gain)
    {
        if (!frames || !rate || channels < 1 || channels > 2)
            return;
        uint32_t format = rate << 2 | channels;
        if (format != m_format.load(std::memory_order_relaxed))
            m_format.store(format, std::memory_order_release);

        uint64_t end = m_writePos.load(std::memory_order_relaxed);
        uint64_t start = m_base + at;
        if (start + frames <= end)
            return;
        if (start < end) {
            samples += (end - start) * channels;
            frames -= end - start;
            start = end;
        }
        uint64_t limit = m_readPos.load(std::memory_order_acquire) + kFrames;
        uint64_t dropped = m_dropped.load(std::memory_order_relaxed);
        // A hole bigger than the ring is dropped as a whole, and a smaller one gets silence.
        if (start - end > kFrames)
            dropped = start;
        else {
            for (uint64_t position = end; position < start; ++position) {
                if (position >= limit) {
                    dropped = start;
                    break;
                }
                put(position, 0, 0);
            }
        }
        const float scale = gain / 32768.0f;
        for (size_t frame = 0; frame < frames; ++frame) {
            uint64_t position = start + frame;
            if (position >= limit) {
                dropped = start + frames;
                break;
            }
            float left = samples[frame * channels] * scale;
            put(position, left, channels > 1 ? samples[frame * channels + 1] * scale : left);
        }
        if (dropped != m_dropped.load(std::memory_order_relaxed))
            m_dropped.store(dropped, std::memory_order_relaxed);
        m_writePos.store(start + frames, std::memory_order_release);
    }

    // How many of the output's frames AX has played since the last restart().
    void played(uint64_t frames)
    {
        m_played.store(m_base + frames, std::memory_order_release);
    }

    // The reader's side.

    // What's been written lately, false before anything has.
    bool format(uint32_t& rate, uint32_t& channels) const
    {
        uint32_t format = m_format.load(std::memory_order_acquire);
        rate = format >> 2;
        channels = format & 3;
        return format;
    }

    // Fills frames frames of each of outputs's channels with what AX is playing plus lead seconds,
    // silence where there's nothing. Mono goes to every channel, and the first two channels of two
    // go to the first two outputs. Returns the frames that weren't silence.
    size_t read(float* const* outputs, uint32_t outputChannels, size_t frames, double lead)
    {
        uint64_t written = m_writePos.load(std::memory_order_acquire);
        uint64_t played = m_played.load(std::memory_order_acquire);
        uint64_t restartAt = m_restartAt.load(std::memory_order_acquire);
        uint64_t dropped = m_dropped.load(std::memory_order_relaxed);
        uint32_t rate = 0;
        uint32_t channels = 0;
        format(rate, channels);

        uint64_t position = std::max(m_readLocal, restartAt);
        size_t got = 0;
        if (rate) {
            uint64_t target = played + static_cast<uint64_t>(std::llround(lead * rate));
            uint64_t slack = static_cast<uint64_t>(std::llround(kSlack * rate));
            // Behind by more than the slack, it jumps. A read that would end past the slack waits,
            // whole, until what plays is back at the reader, so a pause doesn't leave it on the edge.
            if (position + slack < target) {
                position = target;
                m_holding = false;
                m_jumps.fetch_add(1, std::memory_order_relaxed);
            } else if (m_holding && position <= target)
                m_holding = false;
            if (!m_holding && position + frames > target + slack) {
                m_holding = true;
                m_holds.fetch_add(1, std::memory_order_relaxed);
            }
            if (!m_holding && written > position)
                got = static_cast<size_t>(std::min<uint64_t>(frames, written - position));
        }
        for (size_t frame = 0; frame < got; ++frame) {
            uint64_t at = position + frame;
            float left = 0;
            float right = 0;
            if (at >= dropped) {
                left = m_ring[(at % kFrames) * 2];
                right = m_ring[(at % kFrames) * 2 + 1];
            }
            if (outputChannels)
                outputs[0][frame] = left;
            if (outputChannels > 1)
                outputs[1][frame] = channels > 1 ? right : left;
            for (uint32_t channel = 2; channel < outputChannels; ++channel)
                outputs[channel][frame] = 0;
        }
        for (uint32_t channel = 0; channel < outputChannels; ++channel)
            std::fill(outputs[channel] + got, outputs[channel] + frames, 0.0f);
        position += got;
        m_readLocal = position;
        m_readPos.store(position, std::memory_order_release);
        if (got < frames && m_filled)
            m_underruns.fetch_add(1, std::memory_order_relaxed);
        m_filled = got == frames;
        return got;
    }

    // The reader's counts, for the log from any thread: times it jumped ahead to catch up with what
    // plays, waited for it, and ran out part way through a read after a full one.
    unsigned jumps() const { return m_jumps.load(std::memory_order_relaxed); }
    unsigned holds() const { return m_holds.load(std::memory_order_relaxed); }
    unsigned underruns() const { return m_underruns.load(std::memory_order_relaxed); }

private:
    void put(uint64_t position, float left, float right)
    {
        m_ring[(position % kFrames) * 2] = left;
        m_ring[(position % kFrames) * 2 + 1] = right;
    }

    std::vector<float> m_ring;
    // Positions count frames since the tap was made. The writer has written up to m_writePos, the
    // reader has read up to m_readPos, and AX has played up to m_played. Frames before m_restartAt
    // are from an output that's gone, and frames before m_dropped didn't fit.
    std::atomic<uint64_t> m_writePos { 0 };
    std::atomic<uint64_t> m_readPos { 0 };
    std::atomic<uint64_t> m_played { 0 };
    std::atomic<uint64_t> m_restartAt { 0 };
    std::atomic<uint64_t> m_dropped { 0 };
    // Rate times 4 plus channels.
    std::atomic<uint32_t> m_format { 0 };

    // The writer's own: where the current output's frame 0 is.
    uint64_t m_base { 0 };

    // The reader's own.
    uint64_t m_readLocal { 0 };
    bool m_holding { false };
    bool m_filled { false };
    std::atomic<unsigned> m_jumps { 0 };
    std::atomic<unsigned> m_holds { 0 };
    std::atomic<unsigned> m_underruns { 0 };
};

} // namespace Media
