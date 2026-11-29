// The Wii Remote speaker's pump, apart from the console: WiimoteSpeakerHardware is every AX remote,
// WENC and WPAD speaker call it makes, so the Mac test can put a fake behind it. WiimoteInput.cpp has
// the real one and the thread (row WIIMOTE_SPEAKER).
//
// A remote's speaker goes on while the app wants speakers (it sends some sound to remotes) and a Wii
// Remote is connected on that channel: WPADControlSpeaker ON, then PLAY once ON's callback says it's
// done. padscore sets the speaker's volume from the HOME Menu's setting at ON, so nothing here sets
// it. A callback that never comes counts as a failure after kControlWait, and the channel tries again
// after kRetryAfter, at most kMostTries times until the remote reconnects. A system volume of 0
// keeps them off.
//
// The app's mute and the media mute stop what's sending and keep anything new off the speakers,
// which stay on. takeConnected() names the remotes that connected while the app had the
// foreground, once their speaker is on, for the app's connect sound.
//
// Two sources, by WIIMOTE_SPEAKER_SOURCE:
// - ax (default): the sound's AX voice mixes to the remote device and AX makes the remote's samples.
//   Each step takes what AX has 40 at a time with AXRmtGetSamples for each channel that is sending,
//   then AXRmtAdvancePtr, which is for all remotes. More than kMostBacklog waiting are dropped first,
//   so a late step never sends a burst of old sound.
// - pcm: the app hands over the sound already at kRate, and the pump makes 40 of it every
//   kPacketEvery by the clock, catching up at most kMostLate packets after a late step.
// Either way the packets wait in the channel's line of kQueuePackets, and one goes each step that
// WPADCanSendStreamData says the remote can take one, so a busy remote delays the sound instead of
// cutting a hole in it, and the rate stays the source's. A full line drops its oldest. A packet only
// gets encoded as it goes, and a send WPADSendStreamData refuses puts WENC back, so WENC's state stays
// in step with what the remote decoded. The pump steps every kSendStepEvery while a channel has
// sound, every kStepEvery otherwise. WIIMOTE_SPEAKER_LEAD holds a sound's first packet until that
// many are in line. A channel sends while a sound runs on it and for kTailPackets of silence after,
// then nothing until the next sound, and logs what that sound's packets met.
//
// The speakers go OFF at release (HOME, which then has them to itself), on Away or a drop, when the
// app no longer wants them, and at stop(). Nothing sends while the app is in the background.
//
// Threads: step() on the pump thread. release(), acquire(), stop() from ProcUI's callbacks or the
// app's thread. play(), clip() and the switches from the app's thread. done() from padscore's
// callback thread, atomics only. step(), release() and stop() share one lock, so an OFF never
// crosses a send.

#pragma once

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <mutex>
#include <vector>

namespace Present {

namespace WiimoteSpeakerTuning {

constexpr int kChannels = 4;
// AX's remote output and the speaker's ADPCM, samples a second, and what one WPADSendStreamData takes.
// The browser's sound library sends 40 of AX's remote samples every 6.667 ms, so the remote takes 6000.
constexpr uint32_t kRate = 6000;
constexpr uint32_t kPacketSamples = 40;
constexpr uint32_t kPacketBytes = 20;
constexpr int64_t kPacketEvery = 1000000 * kPacketSamples / kRate;
// The pump wakes about twice a packet, and every 1 ms while a channel has sound.
constexpr int64_t kStepEvery = 3000;
constexpr int64_t kSendStepEvery = 1000;
// Packets a channel's line holds while the remote is busy, about 27 ms of sound.
constexpr uint32_t kQueuePackets = 4;
// Samples AX may hold before the oldest get dropped, and packets the pcm source makes up at once.
constexpr uint32_t kMostBacklog = 4 * kPacketSamples;
constexpr int kMostLate = 4;
// Silence after a sound, so the remote's decoder ends at rest.
constexpr int kTailPackets = 3;
constexpr int64_t kControlWait = 500000;
constexpr int64_t kRetryAfter = 5000000;
constexpr int kMostTries = 3;
constexpr int64_t kLogEvery = 10000000;
// The longest sound a channel sends for, in case play() gets a nonsense length.
constexpr int64_t kMostSound = 10000000;

// WPADSpeakerCmd.
constexpr int kOff = 0;
constexpr int kOn = 1;
constexpr int kPlay = 4;

}

// What the app's sounds need from the speakers, so AppSounds doesn't depend on WiimoteInput.
class RemoteSpeakers {
public:
    virtual ~RemoteSpeakers() = default;
    // Channel bits of the speakers that are on and take sound, muted or not.
    virtual uint8_t ready() = 0;
    // The app muted its remote sounds, or media plays and the app mutes them for it.
    virtual bool quiet() = 0;
    // The remote that drives the pointer, -1 for none.
    virtual int pointerOwner() = 0;
    // The app's gain on its remote sounds, 0 to 1.
    virtual float gain() = 0;
    // WIIMOTE_SPEAKER_CONNECT: a sound on each remote that connects.
    virtual bool connectSound() = 0;
    // Whether sounds go as samples through clip() (the pcm source) rather than through AX.
    virtual bool wantsClips() = 0;
    // A sound of microseconds started on mask's speakers through AX's remote mix.
    virtual void playing(uint8_t mask, int64_t microseconds) = 0;
    // The pcm source's sound: frames samples at kRate, which the pump sends at gain(). samples has
    // to stay until the speakers are stopped.
    virtual void clip(uint8_t mask, const int16_t* samples, uint32_t frames) = 0;
    // Whether the app sends any sound to remotes, so the speakers should be on.
    virtual void want(bool) = 0;
    // Channels of remotes that connected while the app ran and whose speaker came on since the
    // last call. A remote that was there at start, or a speaker back on after HOME, isn't one.
    virtual uint8_t takeConnected() = 0;
};

class WiimoteSpeakerHardware {
public:
    virtual ~WiimoteSpeakerHardware() = default;

    // AXRmtGetSamplesLeft, AXRmtGetSamples and AXRmtAdvancePtr. The count is signed: it can come back
    // negative before the ring is in step.
    virtual int32_t samplesLeft() = 0;
    // AXIsInit. The ring doesn't exist before it, and a read then answers -36 or worse.
    virtual bool axUp() { return true; }
    virtual uint32_t samples(int channel, int16_t* out, uint32_t count) = 0;
    virtual uint32_t advance(uint32_t count) = 0;
    // WENCGetEncodeData with the channel's own WENCParams, count samples into (count + 1) / 2 bytes.
    virtual void encode(int channel, bool continuing, const int16_t* samples, uint32_t count, uint8_t* out) = 0;
    // Puts the channel's WENCParams back to before the last encode, for a packet that didn't go.
    virtual void undo(int channel) = 0;
    // WPADCanSendStreamData and WPADSendStreamData, its WPADError.
    virtual bool canSend(int channel) = 0;
    virtual int send(int channel, const uint8_t* data, uint32_t size) = 0;
    // WPADControlSpeaker with a callback that calls WiimoteSpeaker::done(), its result.
    virtual int control(int channel, int command) = 0;
    // WPADGetSpeakerVolume, 0 to 127.
    virtual int volume() = 0;
    // Microseconds on a clock that doesn't go back.
    virtual int64_t now() = 0;
    virtual void log(const char* line) = 0;
};

enum class WiimoteSpeakerSource : uint8_t { Ax, Pcm };

struct WiimoteSpeakerConfig {
    // Off until WIIMOTE_SPEAKER=1.
    bool enabled { false };
    WiimoteSpeakerSource source { WiimoteSpeakerSource::Ax };
    bool connectSound { false };
    // Packets a sound's line holds before its first one goes, 1 to kQueuePackets.
    int lead { 1 };

    // One env.txt line, false for a key that isn't one of these or a value it can't take.
    bool set(const char* key, const char* value)
    {
        auto flag = [&](bool& out) {
            if (!strcmp(value, "1") || !strcmp(value, "0")) {
                out = value[0] == '1';
                return true;
            }
            return false;
        };
        if (!strcmp(key, "WIIMOTE_SPEAKER"))
            return flag(enabled);
        if (!strcmp(key, "WIIMOTE_SPEAKER_CONNECT"))
            return flag(connectSound);
        if (!strcmp(key, "WIIMOTE_SPEAKER_LEAD")) {
            if (value[0] < '1' || value[0] > '0' + static_cast<int>(WiimoteSpeakerTuning::kQueuePackets) || value[1])
                return false;
            lead = value[0] - '0';
            return true;
        }
        if (!strcmp(key, "WIIMOTE_SPEAKER_SOURCE")) {
            if (!strcmp(value, "ax"))
                source = WiimoteSpeakerSource::Ax;
            else if (!strcmp(value, "pcm"))
                source = WiimoteSpeakerSource::Pcm;
            else
                return false;
            return true;
        }
        return false;
    }
};

// A sound at rate as samples at kRate, each the mean of the ones it covers, which is the low pass
// the drop to 6 kHz needs.
inline std::vector<int16_t> remoteSamples(const int16_t* in, uint32_t frames, uint32_t rate)
{
    std::vector<int16_t> out;
    if (!in || !frames || !rate)
        return out;
    const uint64_t count = (static_cast<uint64_t>(frames) * WiimoteSpeakerTuning::kRate + rate - 1) / rate;
    out.reserve(count);
    for (uint64_t index = 0; index < count; ++index) {
        uint64_t from = index * rate / WiimoteSpeakerTuning::kRate;
        uint64_t to = std::min<uint64_t>((index + 1) * rate / WiimoteSpeakerTuning::kRate, frames);
        if (to <= from)
            to = std::min<uint64_t>(from + 1, frames);
        int64_t sum = 0;
        for (uint64_t at = from; at < to; ++at)
            sum += in[at];
        out.push_back(static_cast<int16_t>(sum / static_cast<int64_t>(to - from)));
    }
    return out;
}

class WiimoteSpeaker : public RemoteSpeakers {
public:
    enum class State : uint8_t { Off, TurningOn, Starting, Ready, Failed };

    struct Counts {
        uint32_t sent { 0 };
        // Steps that found a packet waiting and WPADCanSendStreamData false, sends WPADSendStreamData
        // refused, and packets a full line dropped.
        uint32_t busy { 0 };
        uint32_t refused { 0 };
        uint32_t lost { 0 };
        uint32_t ons { 0 };
        uint32_t offs { 0 };
        uint32_t failures { 0 };
    };

    WiimoteSpeaker(WiimoteSpeakerHardware& hardware, const WiimoteSpeakerConfig& config)
        : m_hw(hardware)
        , m_config(config)
    {
        for (auto& done : m_done)
            done.store(kNoAnswer);
    }

    const WiimoteSpeakerConfig& config() const { return m_config; }

    void setPointerOwner(std::function<int()> owner) { m_pointerOwner = std::move(owner); }

    // One pass of the pump thread: present has a bit for each channel with a Wii Remote connected
    // (not Away, not a Pro Controller). The answer is the microseconds until the next pass.
    int64_t step(uint8_t present)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        int64_t now = m_hw.now();
        if (!m_foreground || m_stopped || !m_config.enabled)
            return WiimoteSpeakerTuning::kStepEvery;
        // A remote that shows up after the first step connected while the app ran.
        if (m_sawPresent)
            m_greet |= present & ~m_present;
        m_greet &= present;
        m_present = present;
        m_sawPresent = true;
        if (m_volumeWanted) {
            m_volumeWanted = false;
            m_volume = m_hw.volume();
            say("WiimoteSpeaker: system speaker volume %d of 127%s", m_volume, m_volume ? "" : ", so the speakers stay off");
        }
        bool wanted = m_wanted.load() && m_volume > 0;
        for (int channel = 0; channel < WiimoteSpeakerTuning::kChannels; ++channel)
            power(channel, wanted && (present & (1u << channel)), now);
        bool more[WiimoteSpeakerTuning::kChannels] { };
        if (m_config.source == WiimoteSpeakerSource::Ax)
            pumpAx(now, more);
        else
            pumpPcm(now, more);
        bool busy = false;
        for (int channel = 0; channel < WiimoteSpeakerTuning::kChannels; ++channel) {
            flush(channel, more[channel], now);
            busy |= more[channel] || m_queue[channel].count;
        }
        if (now - m_lastLog >= WiimoteSpeakerTuning::kLogEvery) {
            m_lastLog = now;
            logCounts();
        }
        return busy ? WiimoteSpeakerTuning::kSendStepEvery : WiimoteSpeakerTuning::kStepEvery;
    }

    // From WPADControlSpeaker's callback.
    void done(int channel, int error)
    {
        if (channel >= 0 && channel < WiimoteSpeakerTuning::kChannels)
            m_done[channel].store(error);
    }

    // ProcUI's release: every speaker off now, so HOME finds them free.
    void release()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_foreground = false;
        for (int channel = 0; channel < WiimoteSpeakerTuning::kChannels; ++channel)
            turnOff(channel, "HOME");
    }

    void acquire()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        m_foreground = true;
        // The setting may have changed in HOME, and a remote that connected there was greeted there.
        m_volumeWanted = true;
        m_sawPresent = false;
        for (int channel = 0; channel < WiimoteSpeakerTuning::kChannels; ++channel)
            m_tries[channel] = 0;
    }

    void stop()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        for (int channel = 0; channel < WiimoteSpeakerTuning::kChannels; ++channel)
            turnOff(channel, "stop");
        m_stopped = true;
    }

    // The app's mute and gain for its remote sounds, and media: with muteForMedia, nothing goes to
    // the speakers while the app says media plays.
    void setMuted(bool muted) { m_muted.store(muted); quietNow(); }
    void setGain(float gain) { m_gain.store(std::clamp(gain, 0.0f, 1.0f)); }
    void setMuteForMedia(bool on) { m_muteForMedia.store(on); quietNow(); }
    void setMediaPlaying(bool playing) { m_media.store(playing); quietNow(); }
    // What the app's media session start and stop call: the speakers go quiet while it plays.
    void mediaSession(bool playing)
    {
        m_muteForMedia.store(playing);
        setMediaPlaying(playing);
    }

    State state(int channel)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return valid(channel) ? m_state[channel] : State::Off;
    }
    Counts counts(int channel)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return valid(channel) ? m_counts[channel] : Counts();
    }
    bool sending(int channel)
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return valid(channel) && sendingNow(channel, m_hw.now());
    }
    uint32_t droppedSamples()
    {
        std::lock_guard<std::mutex> locker(m_lock);
        return m_dropped;
    }

    // RemoteSpeakers.
    uint8_t ready() override { return m_config.enabled ? m_ready.load() : 0; }
    bool quiet() override { return muting(); }
    bool connectSound() override { return m_config.enabled && m_config.connectSound; }
    int pointerOwner() override { return m_pointerOwner ? m_pointerOwner() : -1; }
    float gain() override { return m_gain.load(); }
    bool wantsClips() override { return m_config.source == WiimoteSpeakerSource::Pcm; }
    void playing(uint8_t mask, int64_t microseconds) override
    {
        microseconds = std::clamp<int64_t>(microseconds, 0, WiimoteSpeakerTuning::kMostSound);
        int64_t until = m_hw.now() + microseconds + WiimoteSpeakerTuning::kTailPackets * WiimoteSpeakerTuning::kPacketEvery;
        for (int channel = 0; channel < WiimoteSpeakerTuning::kChannels; ++channel) {
            if (!(mask & (1u << channel)))
                continue;
            std::lock_guard<std::mutex> locker(m_untilLock);
            m_until[channel] = std::max(m_until[channel], until);
        }
    }
    void clip(uint8_t mask, const int16_t* samples, uint32_t frames) override
    {
        std::lock_guard<std::mutex> locker(m_clipLock);
        for (int channel = 0; channel < WiimoteSpeakerTuning::kChannels; ++channel) {
            if (mask & (1u << channel))
                m_pending[channel] = { samples, frames, true };
        }
    }
    void want(bool wanted) override { m_wanted.store(wanted); }
    uint8_t takeConnected() override { return m_connected.exchange(0); }

private:
    static constexpr int kNoAnswer = 0x7fffffff;

    struct Clip {
        const int16_t* samples { nullptr };
        uint32_t frames { 0 };
        bool fresh { false };
    };

    bool muting() const { return m_muted.load() || (m_muteForMedia.load() && m_media.load()); }

    static bool valid(int channel) { return channel >= 0 && channel < WiimoteSpeakerTuning::kChannels; }

    void say(const char* format, ...) __attribute__((format(printf, 2, 3)))
    {
        char line[200];
        va_list args;
        va_start(args, format);
        vsnprintf(line, sizeof line, format, args);
        va_end(args);
        m_hw.log(line);
    }

    static const char* commandName(int command)
    {
        switch (command) {
        case WiimoteSpeakerTuning::kOff: return "OFF";
        case WiimoteSpeakerTuning::kOn: return "ON";
        case WiimoteSpeakerTuning::kPlay: return "PLAY";
        }
        return "?";
    }

    void setReady(int channel, bool ready)
    {
        if (ready)
            m_ready.fetch_or(static_cast<uint8_t>(1u << channel));
        else
            m_ready.fetch_and(static_cast<uint8_t>(~(1u << channel)));
    }

    void quietNow()
    {
        if (!muting())
            return;
        {
            std::lock_guard<std::mutex> locker(m_untilLock);
            for (int64_t& until : m_until)
                until = 0;
        }
        std::lock_guard<std::mutex> locker(m_clipLock);
        for (Clip& clip : m_pending)
            clip = { nullptr, 0, true };
    }

    bool sendingNow(int channel, int64_t now)
    {
        if (m_state[channel] != State::Ready || muting())
            return false;
        std::lock_guard<std::mutex> locker(m_untilLock);
        return now < m_until[channel];
    }

    bool command(int channel, int command, int64_t now)
    {
        m_done[channel].store(kNoAnswer);
        int result = m_hw.control(channel, command);
        m_asked[channel] = now;
        if (result != 0) {
            say("WiimoteSpeaker: channel %d WPADControlSpeaker %s = %d", channel, commandName(command), result);
            return false;
        }
        return true;
    }

    void fail(int channel, const char* why, int64_t now)
    {
        ++m_counts[channel].failures;
        ++m_tries[channel];
        say("WiimoteSpeaker: channel %d %s, try %d of %d", channel, why, m_tries[channel], WiimoteSpeakerTuning::kMostTries);
        m_hw.control(channel, WiimoteSpeakerTuning::kOff);
        m_state[channel] = State::Failed;
        m_retryAt[channel] = now + WiimoteSpeakerTuning::kRetryAfter;
        setReady(channel, false);
    }

    void turnOff(int channel, const char* why)
    {
        bool on = m_state[channel] != State::Off && m_state[channel] != State::Failed;
        m_state[channel] = State::Off;
        setReady(channel, false);
        {
            std::lock_guard<std::mutex> locker(m_untilLock);
            m_until[channel] = 0;
        }
        m_playing[channel] = { };
        m_queue[channel].clear();
        if (!on)
            return;
        ++m_counts[channel].offs;
        int result = m_hw.control(channel, WiimoteSpeakerTuning::kOff);
        say("WiimoteSpeaker: channel %d off (%s), WPADControlSpeaker OFF = %d", channel, why, result);
    }

    void power(int channel, bool wanted, int64_t now)
    {
        State& state = m_state[channel];
        if (!wanted) {
            if (state != State::Off)
                turnOff(channel, m_wanted.load() ? "remote gone" : "not wanted");
            m_tries[channel] = 0;
            return;
        }
        int answer = m_done[channel].load();
        switch (state) {
        case State::Failed:
            if (now < m_retryAt[channel] || m_tries[channel] >= WiimoteSpeakerTuning::kMostTries)
                return;
            [[fallthrough]];
        case State::Off:
            ++m_counts[channel].ons;
            m_onAt[channel] = now;
            if (command(channel, WiimoteSpeakerTuning::kOn, now))
                state = State::TurningOn;
            else
                fail(channel, "ON refused", now);
            return;
        case State::TurningOn:
        case State::Starting:
            if (answer == kNoAnswer) {
                if (now - m_asked[channel] >= WiimoteSpeakerTuning::kControlWait)
                    fail(channel, state == State::TurningOn ? "no answer to ON" : "no answer to PLAY", now);
                return;
            }
            if (answer != 0) {
                char why[48];
                snprintf(why, sizeof why, "%s answered %d", state == State::TurningOn ? "ON" : "PLAY", answer);
                fail(channel, why, now);
                return;
            }
            if (state == State::TurningOn) {
                if (command(channel, WiimoteSpeakerTuning::kPlay, now))
                    state = State::Starting;
                else
                    fail(channel, "PLAY refused", now);
                return;
            }
            state = State::Ready;
            m_tries[channel] = 0;
            // WPADControlSpeaker ON starts the remote's decoder at rest, and WENC starts there too.
            m_continuing[channel] = false;
            setReady(channel, true);
            if (m_greet & (1u << channel)) {
                m_greet &= static_cast<uint8_t>(~(1u << channel));
                m_connected.fetch_or(static_cast<uint8_t>(1u << channel));
            }
            say("WiimoteSpeaker: channel %d ready, %d ms after ON", channel, static_cast<int>((now - m_onAt[channel]) / 1000));
            return;
        case State::Ready:
            return;
        }
    }

    // A packet into the channel's line, the oldest out if it's full.
    void enqueue(int channel, const int16_t* samples, int64_t now)
    {
        Queue& queue = m_queue[channel];
        if (queue.count == WiimoteSpeakerTuning::kQueuePackets) {
            queue.pop();
            ++m_counts[channel].lost;
            ++m_sound[channel].lost;
        }
        uint32_t at = (queue.head + queue.count) % WiimoteSpeakerTuning::kQueuePackets;
        memcpy(queue.samples[at], samples, sizeof queue.samples[at]);
        queue.since[at] = now;
        ++queue.count;
    }

    // The line's first packet to the remote if it can take one. more says the source still has sound
    // for the channel, so a sound shorter than the lead still goes once it ends.
    void flush(int channel, bool more, int64_t now)
    {
        using namespace WiimoteSpeakerTuning;
        Queue& queue = m_queue[channel];
        Sound& sound = m_sound[channel];
        if (queue.count && (m_state[channel] != State::Ready || muting()))
            queue.clear();
        if (!queue.count) {
            if (!more && sound.packets)
                endSound(channel);
            return;
        }
        if (!sound.packets && more && queue.count < static_cast<uint32_t>(m_config.lead))
            return;
        if (!m_hw.canSend(channel)) {
            ++m_counts[channel].busy;
            ++sound.busy;
            return;
        }
        uint8_t bytes[kPacketBytes];
        m_hw.encode(channel, m_continuing[channel], queue.samples[queue.head], kPacketSamples, bytes);
        int result = m_hw.send(channel, bytes, kPacketBytes);
        if (result != 0) {
            m_hw.undo(channel);
            ++m_counts[channel].refused;
            ++sound.refused;
            return;
        }
        m_continuing[channel] = true;
        ++m_counts[channel].sent;
        sound.wait = std::max(sound.wait, now - queue.since[queue.head]);
        if (sound.packets)
            sound.gap = std::max(sound.gap, now - sound.last);
        sound.last = now;
        ++sound.packets;
        queue.pop();
    }

    void endSound(int channel)
    {
        Sound& sound = m_sound[channel];
        say("WiimoteSpeaker: channel %d sound: %u packets, %u lost to a full line, busy %u, refused %u, longest wait %d ms, "
            "widest gap %d ms", channel, static_cast<unsigned>(sound.packets), static_cast<unsigned>(sound.lost),
            static_cast<unsigned>(sound.busy), static_cast<unsigned>(sound.refused), static_cast<int>(sound.wait / 1000),
            static_cast<int>(sound.gap / 1000));
        sound = { };
    }

    void pumpAx(int64_t now, bool* more)
    {
        using namespace WiimoteSpeakerTuning;
        for (int channel = 0; channel < kChannels; ++channel)
            more[channel] = sendingNow(channel, now);
        // AX isn't up yet: count the pass, send nothing, and look again on the next one.
        if (!m_hw.axUp()) {
            if (m_axWaits++ == 0)
                say("WiimoteSpeaker: AX isn't initialized, the pump waits for it");
            return;
        }
        if (m_axWaits) {
            say("WiimoteSpeaker: AX is up after %u passes, the pump starts", static_cast<unsigned>(m_axWaits));
            m_axWaits = 0;
        }
        int32_t left = m_hw.samplesLeft();
        if (left < 0) {
            // Advancing by the negative count brings the ring back to empty.
            uint32_t answer = m_hw.advance(static_cast<uint32_t>(left));
            if (m_resyncs++ < 3)
                say("WiimoteSpeaker: AXRmtGetSamplesLeft answered %d, AXRmtAdvancePtr by it answered %d, now %d", static_cast<int>(left),
                    static_cast<int>(answer), static_cast<int>(m_hw.samplesLeft()));
            return;
        }
        if (left > static_cast<int32_t>(kMostBacklog)) {
            uint32_t drop = (static_cast<uint32_t>(left) - kMostBacklog + kPacketSamples - 1) / kPacketSamples * kPacketSamples;
            m_hw.advance(std::min(drop, static_cast<uint32_t>(left)));
            int32_t after = std::max<int32_t>(m_hw.samplesLeft(), 0);
            m_dropped += static_cast<uint32_t>(std::max<int32_t>(left - after, 0));
            left = after;
        }
        int16_t samples[kPacketSamples];
        while (left >= static_cast<int32_t>(kPacketSamples)) {
            for (int channel = 0; channel < kChannels; ++channel) {
                if (!more[channel])
                    continue;
                uint32_t got = m_hw.samples(channel, samples, kPacketSamples);
                if (got < kPacketSamples)
                    memset(samples + got, 0, (kPacketSamples - got) * sizeof samples[0]);
                enqueue(channel, samples, now);
            }
            m_hw.advance(kPacketSamples);
            // The count again rather than the advance's answer, so the loop ends when the ring stops moving.
            int32_t after = m_hw.samplesLeft();
            if (after >= left)
                break;
            left = after;
        }
    }

    void pumpPcm(int64_t now, bool* more)
    {
        using namespace WiimoteSpeakerTuning;
        {
            std::lock_guard<std::mutex> locker(m_clipLock);
            for (int channel = 0; channel < kChannels; ++channel) {
                Clip& pending = m_pending[channel];
                if (!pending.fresh)
                    continue;
                pending.fresh = false;
                m_playing[channel] = { pending.samples, pending.frames, 0, kTailPackets };
            }
        }
        if (!m_nextPacket || now - m_nextPacket > kMostLate * kPacketEvery)
            m_nextPacket = now;
        int16_t samples[kPacketSamples];
        while (m_nextPacket <= now) {
            m_nextPacket += kPacketEvery;
            for (int channel = 0; channel < kChannels; ++channel) {
                Playing& playing = m_playing[channel];
                if (playing.samples && (m_state[channel] != State::Ready || muting()))
                    playing = { };
                if (!playing.samples)
                    continue;
                uint32_t take = playing.at < playing.frames ? std::min(kPacketSamples, playing.frames - playing.at) : 0;
                for (uint32_t index = 0; index < take; ++index)
                    samples[index] = static_cast<int16_t>(playing.samples[playing.at + index] * gain());
                memset(samples + take, 0, (kPacketSamples - take) * sizeof samples[0]);
                playing.at += take;
                if (!take && --playing.tail < 0) {
                    playing = { };
                    continue;
                }
                enqueue(channel, samples, now);
            }
        }
        for (int channel = 0; channel < kChannels; ++channel)
            more[channel] = m_playing[channel].samples != nullptr;
    }

    void logCounts()
    {
        for (int channel = 0; channel < WiimoteSpeakerTuning::kChannels; ++channel) {
            Counts& c = m_counts[channel];
            if (!c.ons && !c.sent)
                continue;
            say("WiimoteSpeaker: channel %d sent %u, busy %u, refused %u, lost %u, on %u, off %u, failed %u", channel,
                static_cast<unsigned>(c.sent), static_cast<unsigned>(c.busy), static_cast<unsigned>(c.refused), static_cast<unsigned>(c.lost),
                static_cast<unsigned>(c.ons), static_cast<unsigned>(c.offs), static_cast<unsigned>(c.failures));
        }
        if (m_dropped)
            say("WiimoteSpeaker: %u remote samples dropped behind", static_cast<unsigned>(m_dropped));
    }

    struct Queue {
        int16_t samples[WiimoteSpeakerTuning::kQueuePackets][WiimoteSpeakerTuning::kPacketSamples];
        // When each packet got in line.
        int64_t since[WiimoteSpeakerTuning::kQueuePackets];
        uint32_t head { 0 };
        uint32_t count { 0 };

        void pop()
        {
            head = (head + 1) % WiimoteSpeakerTuning::kQueuePackets;
            --count;
        }
        void clear() { head = count = 0; }
    };

    // What one sound's packets met, for its line at the end.
    struct Sound {
        uint32_t packets { 0 };
        uint32_t lost { 0 };
        uint32_t busy { 0 };
        uint32_t refused { 0 };
        int64_t wait { 0 };
        int64_t gap { 0 };
        int64_t last { 0 };
    };

    struct Playing {
        const int16_t* samples { nullptr };
        uint32_t frames { 0 };
        uint32_t at { 0 };
        int tail { 0 };
    };

    WiimoteSpeakerHardware& m_hw;
    WiimoteSpeakerConfig m_config;
    std::function<int()> m_pointerOwner;
    std::mutex m_lock;
    std::mutex m_clipLock;
    bool m_foreground { true };
    bool m_stopped { false };
    bool m_volumeWanted { true };
    int m_volume { 0 };
    State m_state[WiimoteSpeakerTuning::kChannels] { };
    std::atomic<int> m_done[WiimoteSpeakerTuning::kChannels];
    int64_t m_asked[WiimoteSpeakerTuning::kChannels] { };
    int64_t m_onAt[WiimoteSpeakerTuning::kChannels] { };
    int64_t m_retryAt[WiimoteSpeakerTuning::kChannels] { };
    int m_tries[WiimoteSpeakerTuning::kChannels] { };
    bool m_continuing[WiimoteSpeakerTuning::kChannels] { };
    // When each channel's sound and tail end. 64-bit atomics take a lock on the console anyway.
    std::mutex m_untilLock;
    int64_t m_until[WiimoteSpeakerTuning::kChannels] { };
    Clip m_pending[WiimoteSpeakerTuning::kChannels];
    Playing m_playing[WiimoteSpeakerTuning::kChannels];
    Queue m_queue[WiimoteSpeakerTuning::kChannels];
    Sound m_sound[WiimoteSpeakerTuning::kChannels];
    Counts m_counts[WiimoteSpeakerTuning::kChannels];
    std::atomic<uint8_t> m_ready { 0 };
    std::atomic<uint8_t> m_connected { 0 };
    uint8_t m_present { 0 };
    uint8_t m_greet { 0 };
    bool m_sawPresent { false };
    std::atomic<bool> m_wanted { false };
    std::atomic<bool> m_muted { false };
    std::atomic<bool> m_muteForMedia { false };
    std::atomic<bool> m_media { false };
    std::atomic<float> m_gain { 1 };
    int64_t m_nextPacket { 0 };
    int64_t m_lastLog { 0 };
    uint32_t m_dropped { 0 };
    uint32_t m_resyncs { 0 };
    uint32_t m_axWaits { 0 };
};

} // namespace Present
