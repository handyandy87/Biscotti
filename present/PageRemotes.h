// The remotes for a Biscotti::View's window.wiiu.input: what's connected and its battery, and the
// motors through WiimoteRumble's gate, which caps whatever a page asks for. Source is WiimoteInput
// on the console, or anything else with info(channel) and rumble(channel, kind, pulse).
//
//   Present::PageRemotes<Present::WiimoteInput> remotes(wiimotes, wiimotes.speakers() != nullptr);
//   view.setRemotes(&remotes);

#pragma once

#include "Biscotti.h"
#include "WiimoteLogic.h"
#include "WiimoteRumble.h"

#include <string>
#include <vector>

namespace Present {

inline const char* remoteKindName(WiimoteKind kind)
{
    switch (kind) {
    case WiimoteKind::Remote:
        return "remote";
    case WiimoteKind::Nunchuk:
        return "nunchuk";
    case WiimoteKind::Classic:
        return "classic";
    case WiimoteKind::Pro:
        return "pro";
    default:
        return "";
    }
}

// What the page sees of one channel. False when nothing usable is there, an away remote included.
inline bool pageRemote(int channel, const WiimoteInfo& info, bool speakers, Biscotti::RemoteInfo& out)
{
    if (!info.connected || info.link != WiimoteLink::Connected || info.kind == WiimoteKind::None)
        return false;
    out.channel = channel;
    out.kind = remoteKindName(info.kind);
    out.battery = info.battery;
    out.charging = info.charging;
    // The reader sends no pulse to a Pro Controller, and it has no speaker.
    out.rumble = info.kind != WiimoteKind::Pro;
    out.speaker = speakers && info.kind != WiimoteKind::Pro;
    return true;
}

inline const std::vector<std::string>& pageRumblePatterns()
{
    static const std::vector<std::string> patterns { "hover", "select", "connect", "error" };
    return patterns;
}

inline bool rumbleKindNamed(const std::string& name, WiimoteRumbleKind& kind)
{
    static const WiimoteRumbleKind kinds[] { WiimoteRumbleKind::Hover, WiimoteRumbleKind::Select, WiimoteRumbleKind::Connect, WiimoteRumbleKind::Error };
    const std::vector<std::string>& names = pageRumblePatterns();
    for (size_t i = 0; i < names.size(); ++i) {
        if (names[i] == name) {
            kind = kinds[i];
            return true;
        }
    }
    return false;
}

// A page's own pulse, milliseconds in. The gate clamps it to WiimoteRumbleTuning's limits.
inline WiimotePulse pagePulse(int on, int off, int count)
{
    WiimotePulse pulse;
    pulse.on = on > 0 ? int64_t(on) * 1000 : 0;
    pulse.off = off > 0 ? int64_t(off) * 1000 : 0;
    pulse.count = count <= 0 ? 0 : count > 255 ? 255 : uint8_t(count);
    return pulse;
}

template<typename Source>
class PageRemotes : public Biscotti::Remotes {
public:
    // speakers: WIIMOTE_SPEAKER is on, so a Wii Remote's speaker can play.
    PageRemotes(Source& source, bool speakers)
        : m_source(source)
        , m_speakers(speakers)
    {
    }

    std::vector<Biscotti::RemoteInfo> list() override
    {
        std::vector<Biscotti::RemoteInfo> remotes;
        for (int channel = 0; channel < WiimoteRumbleTuning::kChannels; ++channel) {
            Biscotti::RemoteInfo remote;
            if (pageRemote(channel, m_source.info(channel), m_speakers, remote))
                remotes.push_back(remote);
        }
        return remotes;
    }
    std::vector<std::string> patterns() override { return pageRumblePatterns(); }
    bool rumble(int channel, const std::string& pattern, int on, int off, int count) override
    {
        if (channel < -1 || channel >= WiimoteRumbleTuning::kChannels)
            return false;
        WiimoteRumbleKind kind;
        if (!pattern.empty())
            return rumbleKindNamed(pattern, kind) && m_source.rumble(channel, kind);
        WiimotePulse pulse = pagePulse(on, off, count);
        if (!pulse.on || !pulse.count)
            return false;
        return m_source.rumble(channel, WiimoteRumbleKind::Select, pulse);
    }

private:
    Source& m_source;
    bool m_speakers;
};

} // namespace Present
