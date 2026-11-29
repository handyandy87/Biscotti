// The Wii Remote's motor: named pulses, the gate that lets one through, and what the motor should be
// at a given time. WPADControlMotor is only on or off. The system's patterns are a bit mask over
// frames at 60 a second, one bit a frame, low bit first, and so are the named ones here. An app's own
// pulse can also be an on time, an off time and a count. Nothing of the console's in it, and every
// time is in microseconds.
//
// The gate follows the Wii U Menu: nothing for a remote with no motor, while a video plays or with
// rumble turned off, and a pulse that starts while the last one on that channel still runs is dropped,
// unless it is a stronger kind (Error over Connect over Select over Hover), which replaces it. No pulse
// runs past kMostFrames or kMostOn on or kMostCount times, so a motor can't stay on whatever an app asks.

#pragma once

#include <cstdint>

namespace Present {

enum class WiimoteRumbleKind : uint8_t {
    // The pointer went onto something that takes a click. The Menu's only pattern.
    Hover,
    // An app's own select. Nothing fires it, since the Menu doesn't buzz on A.
    Select,
    // A remote connected.
    Connect,
    // An app's own error.
    Error,
};

struct WiimotePulse {
    int64_t on { 0 };
    int64_t off { 0 };
    uint8_t count { 0 };
    // Frames at 60 a second and the bit for each. A pulse with frames set uses these and ignores
    // on, off and count.
    uint32_t mask { 0 };
    uint8_t frames { 0 };
};

namespace WiimoteRumbleTuning {

constexpr int kChannels = 4;
constexpr int kFramesPerSecond = 60;
// Hard limits on any pulse.
constexpr int64_t kMostOn = 200000;
constexpr int64_t kMostOff = 500000;
constexpr uint8_t kMostCount = 4;
constexpr uint8_t kMostFrames = 12;
// The Menu's hover pattern: 1011 over 12 frames, on 33 ms, off 17 ms, on 17 ms, then quiet to 200 ms.
constexpr uint32_t kHoverMask = 0xb;
constexpr uint8_t kHoverFrames = 12;
// A connecting remote: a duty of 0.8 over 10 frames, which comes out as 4 frames on in every 5, the
// first of them off.
constexpr uint32_t kConnectMask = 0x3de;
constexpr uint8_t kConnectFrames = 10;
// An app's select, not the system's.
constexpr int64_t kSelectOn = 50000;
constexpr int64_t kErrorOn = 60000;
constexpr int64_t kErrorOff = 80000;

}

// kind's pulse.
inline WiimotePulse wiimotePulse(WiimoteRumbleKind kind)
{
    WiimotePulse pulse;
    switch (kind) {
    case WiimoteRumbleKind::Hover:
        pulse.mask = WiimoteRumbleTuning::kHoverMask;
        pulse.frames = WiimoteRumbleTuning::kHoverFrames;
        break;
    case WiimoteRumbleKind::Select:
        pulse.on = WiimoteRumbleTuning::kSelectOn;
        pulse.count = 1;
        break;
    case WiimoteRumbleKind::Connect:
        pulse.mask = WiimoteRumbleTuning::kConnectMask;
        pulse.frames = WiimoteRumbleTuning::kConnectFrames;
        break;
    case WiimoteRumbleKind::Error:
        pulse.on = WiimoteRumbleTuning::kErrorOn;
        pulse.off = WiimoteRumbleTuning::kErrorOff;
        pulse.count = 2;
        break;
    }
    return pulse;
}

// pulse inside the hard limits. One with no on time or no count does nothing.
inline WiimotePulse wiimoteSafePulse(WiimotePulse pulse)
{
    using namespace WiimoteRumbleTuning;
    if (pulse.frames) {
        if (pulse.frames > kMostFrames)
            pulse.frames = kMostFrames;
        pulse.mask &= (1u << pulse.frames) - 1;
        if (!pulse.mask)
            pulse.frames = 0;
        pulse.on = pulse.off = 0;
        pulse.count = pulse.frames ? 1 : 0;
        return pulse;
    }
    pulse.mask = 0;
    pulse.on = pulse.on < 0 ? 0 : pulse.on > kMostOn ? kMostOn : pulse.on;
    pulse.off = pulse.off < 0 ? 0 : pulse.off > kMostOff ? kMostOff : pulse.off;
    pulse.count = pulse.count > kMostCount ? kMostCount : pulse.count;
    if (!pulse.on)
        pulse.count = 0;
    return pulse;
}

// How long pulse runs, from its first on to its last off, for a pulse inside the limits.
inline int64_t wiimotePulseLength(const WiimotePulse& pulse)
{
    if (pulse.frames)
        return (pulse.frames * int64_t(1000000) + WiimoteRumbleTuning::kFramesPerSecond - 1) / WiimoteRumbleTuning::kFramesPerSecond;
    return (pulse.on + pulse.off) * pulse.count - pulse.off;
}

inline const char* wiimoteRumbleName(WiimoteRumbleKind kind)
{
    switch (kind) {
    case WiimoteRumbleKind::Hover: return "hover";
    case WiimoteRumbleKind::Select: return "select";
    case WiimoteRumbleKind::Connect: return "connect";
    case WiimoteRumbleKind::Error: break;
    }
    return "error";
}

class WiimoteRumble {
public:
    // Whether kind's pulse starts on channel at now. enabled is the switch and the system's setting,
    // media says a video's audio is playing, motor says the device on the channel has one.
    bool start(int channel, WiimoteRumbleKind kind, WiimotePulse pulse, int64_t now, bool enabled, bool media,
        bool motor = true)
    {
        if (!valid(channel) || !enabled || media || !motor)
            return false;
        pulse = wiimoteSafePulse(pulse);
        if (!pulse.count)
            return false;
        Channel& c = m_channels[channel];
        if (c.running && now - c.start < wiimotePulseLength(c.pulse) && rank(kind) <= rank(c.kind))
            return false;
        c.kind = kind;
        c.running = true;
        c.pulse = pulse;
        c.start = now;
        return true;
    }

    void stop(int channel)
    {
        if (valid(channel))
            m_channels[channel].running = false;
    }

    void stopAll()
    {
        for (auto& c : m_channels)
            c.running = false;
    }

    // What the motor on channel should be at now. A pulse that has finished stops running.
    bool motor(int channel, int64_t now)
    {
        if (!valid(channel))
            return false;
        Channel& c = m_channels[channel];
        if (!c.running)
            return false;
        int64_t elapsed = now - c.start;
        if (elapsed < 0 || elapsed >= wiimotePulseLength(c.pulse)) {
            if (elapsed >= 0)
                c.running = false;
            return false;
        }
        if (c.pulse.frames)
            return (c.pulse.mask >> (elapsed * WiimoteRumbleTuning::kFramesPerSecond / 1000000)) & 1;
        return elapsed % (c.pulse.on + c.pulse.off) < c.pulse.on;
    }

    bool running(int channel) const { return valid(channel) && m_channels[channel].running; }

    // When the running pulse on channel ends, for a reader that sleeps between steps.
    int64_t endsAt(int channel) const
    {
        if (!running(channel))
            return 0;
        const Channel& c = m_channels[channel];
        return c.start + wiimotePulseLength(c.pulse);
    }

private:
    struct Channel {
        bool running { false };
        WiimotePulse pulse;
        int64_t start { 0 };
        WiimoteRumbleKind kind { WiimoteRumbleKind::Hover };
    };

    static bool valid(int channel) { return channel >= 0 && channel < WiimoteRumbleTuning::kChannels; }
    static int rank(WiimoteRumbleKind kind) { return static_cast<int>(kind); }

    Channel m_channels[WiimoteRumbleTuning::kChannels];
};

// What the pointer is over, from the app's hit test: 0 for nothing that takes a click, any other
// number for the thing it is. A change to a new nonzero target is a hover.
class WiimoteHover {
public:
    // True when the target on channel's pointer changed. entered is true when it changed to
    // something that takes a click.
    bool update(int channel, uint32_t target, bool& entered)
    {
        entered = false;
        if (channel == m_channel && target == m_target)
            return false;
        bool sameChannel = channel == m_channel;
        m_channel = channel;
        m_target = target;
        entered = target != 0;
        return sameChannel || target != 0;
    }

    // The pointer hid or changed hands. True when it was over something.
    bool clear()
    {
        bool was = m_target != 0;
        m_target = 0;
        m_channel = -1;
        return was;
    }

    uint32_t target() const { return m_target; }
    int channel() const { return m_channel; }

private:
    int m_channel { -1 };
    uint32_t m_target { 0 };
};

} // namespace Present
