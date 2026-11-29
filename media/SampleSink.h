// Samples a page pushed through MSE, already demuxed and in decode order per track. WebCore keeps
// what's buffered and hands samples again after a seek. Every call comes on the View's thread.

#pragma once

#include "Demuxer.h"

#include <cstdint>
#include <functional>

namespace Media {

class SampleSink {
public:
    virtual ~SampleSink() = default;
    // A track and its setup: SPS and PPS, or the AudioSpecificConfig. Called again when they change,
    // before the first sample that goes with the new setup. Every track configured plays, one video
    // and one audio at most, and a second of either kind takes the first one's place.
    virtual void configure(const Track&) = 0;
    virtual void enqueue(uint32_t trackId, const Sample&, uint32_t timescale) = 0;
    // Drops what's queued for the track and not yet decoded, for a seek or a remove.
    virtual void flush(uint32_t trackId) = 0;
    virtual bool readyForMore(uint32_t trackId) = 0;
    // Called once, on the View's thread, when readyForMore turns true.
    virtual void whenReadyForMore(uint32_t trackId, std::function<void()>) = 0;
    virtual void endOfTrack(uint32_t trackId) = 0;
    // Where playing restarts after a seek; pictures and audio before it don't go out. Everything
    // queued goes, so the samples for the new place come after it.
    virtual void seekTo(double seconds) = 0;
    virtual void setDuration(double seconds) = 0;
};

} // namespace Media
