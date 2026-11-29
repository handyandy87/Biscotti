// Hands out AX voices to the sources that play at once. A source asks for the voices it needs,
// gets them at priority 31 with a gain and a mute of its own, and gives them back when it's done.
// AX adds the voices up, so nothing here mixes. The voices stop while the app is without the
// foreground and start again when it's back.
//
// Every voice call for a source comes from the one thread that drives it, the way AX wants, except
// the volume ramps, which AX's frame callback runs unless AUDIO_GAIN_RAMP=0, and only while a source
// is out, and the stop at a release. Otherwise gain changes step. A ProcUI release stops every
// playing source's voices from ProcUI's thread, ahead of the release callbacks that can wait, and
// the acquire only marks the change, which the source's thread makes the next time it calls in,
// every few milliseconds for a playing source. A source's voices start and stop in the same AX frame.
//
// Internal.

#pragma once

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

struct AXVoice;

namespace Media::Audio {

// A source's voices and level as AX's frame callback sees them, in Voices.cpp.
struct VoiceRamp;
// Whether AX took one voice back, which its callback sets, in Voices.cpp.
struct VoiceLoss;

class Voices {
public:
    class Source {
    public:
        ~Source();
        Source(const Source&) = delete;
        Source& operator=(const Source&) = delete;

        size_t count() const { return m_voices.size(); }
        AXVoice* voice(size_t index) const { return m_voices[index]; }

        // Every call below comes from the source's own thread.

        // 0 to 1 on every voice, and a mute that keeps the gain for later. With the ramps on a
        // playing source gets there over kRampFrames AX frames.
        void setGain(float);
        void setMuted(bool);
        // Asks for the voices to play or stop. They only play while the app has the foreground.
        void play();
        void stop();
        // Makes a release or acquire that came since the last call. play(), stop() and the gain
        // calls do this too.
        void follow();
        // Whether the voices are playing now, and whether they would be with the foreground.
        bool running() const;
        bool wanted() const;
        // Voices of this source that AX took back for someone else. Those are left alone when the
        // source goes, and the rest are stopped and freed.
        uint32_t takenBack() const;
        // Whether AX took back the voice at index, which then belongs to someone else.
        bool taken(size_t index) const;

        // AX frames a gain change takes on playing voices.
        static constexpr unsigned kRampFrames = 4;

    private:
        friend class Voices;
        Source(Voices&, std::vector<AXVoice*>, std::vector<std::unique_ptr<VoiceLoss>>, VoiceRamp*);
        // Sets the voices' state and volume to what they should be. Called with the owner's lock.
        void applyLocked();
        // The voices AX hasn't taken back, the only ones the source may still set.
        std::vector<AXVoice*> keptVoices() const;

        Voices& m_owner;
        std::vector<AXVoice*> m_voices;
        // Where the frame callback picks up the level, null when the source sets it itself.
        VoiceRamp* m_ramp { nullptr };
        // One for each voice, the context AX hands its callback.
        std::vector<std::unique_ptr<VoiceLoss>> m_losses;
        float m_gain { 1 };
        bool m_muted { false };
        bool m_wanted { false };
        // What the voices were last set to.
        bool m_running { false };
        // Stopped by a release while wanted, so the acquire starts them again.
        bool m_held { false };
        uint16_t m_level { 0x8000 };
    };

    // The allocator, made on the first call, which registers for ProcUI's release and acquire.
    static Voices& shared();

    // count voices, stopped, for the caller to set up between AXVoiceBegin and AXVoiceEnd. Starts
    // AX first if nobody has. Null with error set when AX has too few free.
    std::unique_ptr<Source> take(unsigned count, std::string& error);

    // ProcUI's release and acquire. The early release stops every playing source's voices then and
    // there, unless AUDIO_RELEASE_STOP=0, and runs ahead of the release callbacks that can wait. The
    // release waits up to 100 ms for any source still playing to stop. The Mac checks call them
    // directly.
    void foregroundReleasedEarly();
    void foregroundReleased();
    void foregroundAcquired();
    bool foreground() const;

    // Closes the AX user sections a failed AXUserEnd left open on the calling thread, which hold every
    // voice the thread sets up after. With the lock held no section of ours is open, so any AX
    // reports is one left open. How many it closed.
    unsigned closeLeftOpen();

    // Sources out now, and voices in them.
    size_t sources() const;
    size_t voices() const;

    Voices(const Voices&) = delete;
    Voices& operator=(const Voices&) = delete;

private:
    Voices();
    void giveBack(Source&);

    mutable std::mutex m_lock;
    std::condition_variable m_changed;
    std::vector<Source*> m_sources;
    bool m_foreground { true };
};

} // namespace Media::Audio
