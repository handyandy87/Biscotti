// UI sounds as one-shot AX voices, from samples copied once into a block of their own. A few mono
// voices, taken once, play them in turn, so a sound never takes a voice from a page's video or
// audio, and a sound past the last voice cuts off the one next in turn. One sound can loop on a
// voice of its own. Nothing feeds them, so they never touch a player's ring.
//
// Internal.

#pragma once

#include "NativeAssets.h"
#include "SoundTrace.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace Present {

class UiSoundBank {
public:
    // Voices a bank takes at most.
    static constexpr unsigned kMaxVoices = 4;

    UiSoundBank();
    ~UiSoundBank();

    UiSoundBank(const UiSoundBank&) = delete;
    UiSoundBank& operator=(const UiSoundBank&) = delete;

    // Copies each of names that find has as sound i, its index in names, and takes voices, at most
    // kMaxVoices. False with no sounds, and why says why. With tail each sound has zeros after it
    // and fades out, and a sound goes on an idle voice first, but sound keepEnd keeps its end unfaded. who goes in AX's start line.
    bool load(const std::vector<std::string>& names, const std::function<const Asset*(const std::string&)>& find, std::string& why,
        bool tail = true, unsigned voices = 2, const char* who = "the UI sounds", int keepEnd = -1);
    // How long sound plays once through, in milliseconds, 0 for one find didn't have.
    double milliseconds(int sound) const;
    // Plays sound from the start, if find had it, at rate times its own, at volume (0 to 1), and on
    // the GamePad alone when gamePadOnly. False when nothing started.
    bool play(int sound, double rate = 1, bool gamePadOnly = false, float volume = 1);
    // The same on the TV and GamePad when tv, and on the Wii Remote speakers in remotes' channel bits
    // at remoteVolume, through AX's remote mix: AX makes the remotes' samples and WiimoteSpeaker
    // sends them. A voice that played on a remote has its remote mix cleared for the next sound.
    bool play(int sound, double rate, float volume, bool tv, uint8_t remotes, float remoteVolume);
    // The same at its own rate on the TV when tv and the GamePad when gamePad, either alone or both.
    bool playOn(int sound, float volume, bool tv, bool gamePad);
    // What the last AXSetVoiceDeviceMix for a remote returned, 0 before any.
    int32_t lastRemoteResult() const { return m_lastRemoteResult; }
    // Plays sound from the start and then repeats it from fromMs in, on a voice of its own that nothing
    // else cuts, until stopLoop. A second loop replaces the first. False when nothing played.
    bool loop(int sound, double fromMs, bool gamePadOnly = false);
    // Stops the loop, if one is playing.
    void stopLoop();
    bool looping() const { return m_loopVoice >= 0; }
    // The frame the loop's voice is at and its sample rate, -1 and 0 with no loop or after AX took
    // the voices back. One read of the voice's offsets.
    int64_t loopOffset() const;
    uint32_t loopRate() const { return m_loopRate; }
    // AX's frame callbacks counted since it started.
    static uint32_t axFrames();
    // How many of names find had, and the bytes they take.
    int count() const;
    size_t bytes() const { return m_size; }
    // A sound's samples and its frames, null and 0 for one find didn't have. With the tail on, the
    // frames after the last are zeros.
    const int16_t* samples(int sound) const;
    uint32_t frames(int sound) const;
    // A sound's own rate, 0 for one find didn't have.
    uint32_t rate(int sound) const;
    // Names sounds in the trace's lines, by index.
    void nameSounds(std::function<const char*(int)> name);
    // With AUDIO_SOUND_TRACE=1, a line about load(), a line about the last play, and lines for the
    // plays that ended and the holds on the trace alarm's core since the last call. Empty with the
    // trace off.
    const std::string& traceStart() const { return m_traceStart; }
    const std::string& traceLine() const { return m_traceLine; }
    std::vector<std::string> traceDue();
    // The voice the last sound went on, and whether it was still playing one and cut it off.
    unsigned lastVoice() const { return m_lastVoice; }
    bool lastCut() const { return m_lastCut; }

private:
    bool start(int sound, double rate, float volume, bool tv, bool drc, uint8_t remotes, float remoteVolume);
    // Whether the bank has voices to play on. Closes a user section left open on this thread, and
    // after AX took back any of the bank's voices gives up the rest and takes a new set, with one
    // line. Resets the loop, the turn and the remote marks then.
    bool haveVoices();

    struct Loaded {
        int16_t* samples { nullptr };
        uint32_t frames { 0 };
        uint32_t rate { 0 };
        // Its last frames fade out, so a loop ends before them.
        bool faded { false };
    };
    std::vector<Loaded> m_sounds;
    int16_t* m_samples { nullptr };
    size_t m_size { 0 };
    struct Taken;
    std::unique_ptr<Taken> m_taken;
    unsigned m_next { 0 };
    bool m_tail { true };
    unsigned m_lastVoice { 0 };
    bool m_lastCut { false };
    bool m_remoteVoice[kMaxVoices] { };
    int32_t m_lastRemoteResult { 0 };
    // The voice the loop is on, -1 for none.
    int m_loopVoice { -1 };
    uint32_t m_loopRate { 0 };
    // The voice for the next sound: never the loop's, then an idle one, then the next in turn. Sets
    // m_lastVoice and m_lastCut.
    unsigned takeVoice();
    // Sets a voice's mix for the Wii Remotes in remotes' channel bits, none clearing it.
    void setRemotes(unsigned picked, uint8_t remotes, float remoteVolume);
    std::function<const char*(int)> m_name;
    bool m_trace { false };
    std::vector<uint32_t> m_checks;
    std::vector<uint32_t> m_peaks;
    int m_onVoice[kMaxVoices] { -1, -1, -1, -1 };
    std::vector<SoundTrace::Play> m_plays;
    std::string m_traceStart;
    std::string m_traceLine;
    const char* soundLabel(int sound) const;
    void traceLoad();
    void tracePlay(int sound, unsigned voice, uint32_t sampleRate);
};

} // namespace Present
