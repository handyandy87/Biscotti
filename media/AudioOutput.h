// 16-bit PCM out through the console's audio (AX), to the TV and the GamePad at once. Each
// channel is a voice from audio/Voices.h, with the mix rows audio/Layout.h gives it for the TV
// setting read at open(), looping over a ring buffer that write() keeps filled ahead
// of where the voice is playing, and played() says how far it has got, which makes it the clock the
// player keeps video in step with. Every channel's ring is in one allocation, inside one 512 MiB
// block of physical memory as AX needs (audio/RingBlock.h). played() zeroes what the voices have
// played, so a voice that gets past what was written plays silence. The voices stop while the app
// is without the foreground, and so does the clock. Every call takes the output's lock, so close() on one thread and
// write() or played() on another never see the rings half gone. close() stops the voices and waits
// out two AX frames before it frees the rings, so AX never reads freed memory.
//
// Internal.

#pragma once

#include "AudioPosition.h"
#include "audio/Layout.h"
#include "audio/RingGuard.h"
#include "audio/Voices.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace Media {

class AudioOutput {
public:
    AudioOutput() = default;
    ~AudioOutput();

    AudioOutput(const AudioOutput&) = delete;
    AudioOutput& operator=(const AudioOutput&) = delete;

    // A channel's ring, in frames at the stream's rate: about a third of a second at 48 kHz, which
    // is how long the feed thread can go without a turn before the voices run dry.
    static constexpr uint32_t kDefaultRingFrames = 16384;
    static constexpr uint32_t kFewestRingFrames = 4096;
    static constexpr uint32_t kMostRingFrames = 65536;
    // The ring for an AUDIO_RING_FRAMES value: kFewestRingFrames to kMostRingFrames, rounded down
    // to a multiple of 1024, and kDefaultRingFrames when unset. note says why a value was changed or
    // ignored, nullptr when it wasn't.
    static uint32_t ringFramesFor(const char* value, const char*& note)
    {
        note = nullptr;
        if (!value || !*value)
            return kDefaultRingFrames;
        char* end = nullptr;
        long frames = strtol(value, &end, 10);
        if (*end || frames <= 0) {
            note = "isn't a number of frames, so the default";
            return kDefaultRingFrames;
        }
        if (frames < static_cast<long>(kFewestRingFrames)) {
            note = "is under the fewest, so the fewest";
            return kFewestRingFrames;
        }
        if (frames > static_cast<long>(kMostRingFrames)) {
            note = "is over the most, so the most";
            return kMostRingFrames;
        }
        if (frames % 1024)
            note = "isn't a multiple of 1024, so rounded down";
        return static_cast<uint32_t>(frames) / 1024 * 1024;
    }

    // The channels of layout, up to six and the GamePad's two, at sampleRate. Starts AX at 48 kHz if nothing has
    // started it yet. write() takes them in the layout's order.
    bool open(uint32_t sampleRate, const Audio::Layout&);
    // One or two channels, as Layout::standard() has them.
    bool open(uint32_t sampleRate, uint32_t channels);
    void close();
    // close() on each, with one wait between stopping all their voices and freeing their rings in
    // place of one wait each.
    static void closeAll(const std::vector<AudioOutput*>&);

    // Frames that fit before write() would catch up with what's still to play, and frames
    // written that haven't played.
    size_t space();
    size_t queued();
    // Takes up to space() frames of interleaved samples. Returns how many it took.
    size_t write(const int16_t* samples, size_t frames);

    // Starts playing what's been written, and pauses and resumes.
    void play();
    void pause();
    // Whether the voices are stopped for a release, and would play otherwise.
    bool held();
    // Whether AX took back any of the voices. The clock holds from then on, so a user that has no
    // stuck watch of its own closes and opens the output again.
    bool lost();
    // 0 to 1, on every channel. The clock runs the same at any volume.
    void setVolume(float);
    // Scales every channel's TV and GamePad rows by bus, a gain of 0 leaving that screen out, and
    // sets the voices' mix to them while they play. open() starts at 1 and 1, or the layout's own.
    void setBus(const Audio::Bus&);

    // Frames played since open(), and how many times playing caught up with writing and went
    // over old or empty samples.
    uint64_t played();
    // Frames written since open(), counting the ones playing went over when it caught up, so the
    // next write() goes out at this frame.
    uint64_t written() const
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_written;
    }
    unsigned underruns() const
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_underruns;
    }
    // In all since this object was made: position reads played() left out because they couldn't
    // be right, and outputs opened at AX's own rate, whose voices don't resample.
    unsigned ignoredReads() const
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_position.ignored();
    }
    unsigned unresampledOpens() const
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_unresampledOpens;
    }

    // Closes the AX user sections a failed AXUserEnd left open on the calling thread, which keep every
    // voice it sets up from moving. How many.
    static unsigned closeLeftOpen() { return Audio::Voices::shared().closeLeftOpen(); }

    uint32_t sampleRate() const { return m_sampleRate; }
    const Audio::Layout& layout() const { return m_layout; }
    // The TV setting open() read, whether the LFE went into the rows, and whether each channel went
    // to its own TV channel.
    uint32_t tvMode() const { return m_tvMode; }
    bool lfeMixed() const { return m_lfeMixed; }
    bool discrete() const { return m_discrete; }
    const std::string& error() const { return m_error; }
    // Each voice as AX sees it, for the log: its state, whether AX runs it, where it is, its laps
    // and the changes still waiting for the DSP, how many voices AX took back since open(), and
    // the cores the first acquire, setup, start and stop ran on.
    std::string describe();

private:
    // The TV mode, the layout and each voice's row, two lines.
    void logRows(const std::vector<Audio::Row>&);
    // The calls above, with m_lock held.
    void closeLocked();
    uint64_t playedLocked();
    size_t spaceLocked();

    // Over everything below. Only closeLocked() frees a ring, and it empties m_rings first.
    mutable std::mutex m_lock;
    std::unique_ptr<Audio::Voices::Source> m_source;
    // The one allocation every ring is in, and each channel's ring in it.
    void* m_block { nullptr };
    std::vector<int16_t*> m_rings;
    uint32_t m_ringFrames { 0 };
    uint32_t m_sampleRate { 0 };
    Audio::Layout m_layout;
    uint32_t m_tvMode { Audio::TvStereo };
    bool m_lfeMixed { false };
    bool m_discrete { false };
    uint64_t m_written { 0 };
    AudioPosition m_position;
    unsigned m_underruns { 0 };
    unsigned m_unresampledOpens { 0 };
    // The core of the first voice calls since open(), -1 before the call.
    int m_acquireCore { -1 };
    int m_setupCore { -1 };
    int m_startCore { -1 };
    int m_stopCore { -1 };
    // Zeroes what the voices played, unless AUDIO_RING_ZERO=0 at open().
    Audio::RingGuard m_guard;
    bool m_zeroPlayed { true };
    unsigned m_ignoredLogged { 0 };
    // What played() last read off the voices, which it keeps answering once AX took one back.
    uint64_t m_lastPlayed { 0 };
    bool m_lossLogged { false };
    bool m_playing { false };
    std::string m_error;
};

} // namespace Media
