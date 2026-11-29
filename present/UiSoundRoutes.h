// Where each of an app's UI sounds plays: the TV and GamePad, a Wii Remote's speaker, or both. An
// app sets a route per action, like its key map, and everything not set stays on the TV. One play is
// one AX voice whatever the route, so a sound on both never plays twice.
//
// A remote route names the remote by its channel, the one with the pointer, the one whose button
// made the sound, or every one. When the route finds no speaker that's on (no remote there, the
// speaker off, WIIMOTE_SPEAKER=0), the sound plays on the TV instead, so a GamePad user still hears
// it. A speaker that's there but muted by the app takes nothing and the TV doesn't stand in.

#pragma once

#include "UiSoundActions.h"

#include <array>
#include <cstdint>
#include <string>

namespace Present {

enum class UiSoundTarget : uint8_t { Tv, Remote, Both };

enum class UiRemote : uint8_t {
    // The remote whose button made the sound, the pointer's owner when nothing says.
    Source,
    Pointer,
    All,
    Channel,
};

struct UiSoundRoute {
    UiSoundTarget target { UiSoundTarget::Tv };
    UiRemote remote { UiRemote::Source };
    // For UiRemote::Channel, 0 to 3.
    int8_t channel { 0 };

    bool remoteToo() const { return target != UiSoundTarget::Tv; }
    bool tvToo() const { return target != UiSoundTarget::Remote; }
};

// Where one play goes: the TV or not, and the remote channels.
struct UiSoundOut {
    bool tv { true };
    uint8_t remotes { 0 };
};

// route for a sound that source (-1 for none) made, with the pointer's owner (-1 for none), ready the
// channel bits of the speakers that are on and quiet whether the app muted them.
inline UiSoundOut uiSoundOut(const UiSoundRoute& route, int source, int pointerOwner, uint8_t ready, bool quiet)
{
    UiSoundOut out;
    out.tv = route.tvToo();
    if (!route.remoteToo())
        return out;
    auto bit = [](int channel) { return channel >= 0 && channel < 4 ? static_cast<uint8_t>(1u << channel) : static_cast<uint8_t>(0); };
    uint8_t wanted = 0;
    switch (route.remote) {
    case UiRemote::Source:
        wanted = bit(source >= 0 ? source : pointerOwner);
        break;
    case UiRemote::Pointer:
        wanted = bit(pointerOwner);
        break;
    case UiRemote::All:
        wanted = 0xf;
        break;
    case UiRemote::Channel:
        wanted = bit(route.channel);
        break;
    }
    wanted &= ready;
    if (!wanted) {
        out.tv = true;
        return out;
    }
    if (!quiet)
        out.remotes = wanted;
    return out;
}

// "tv", "remote" or "both", false for anything else.
inline bool uiSoundTargetNamed(const std::string& name, UiSoundTarget& target)
{
    if (name == "tv")
        target = UiSoundTarget::Tv;
    else if (name == "remote")
        target = UiSoundTarget::Remote;
    else if (name == "both")
        target = UiSoundTarget::Both;
    else
        return false;
    return true;
}

// Where window.wiiu.sound.play(name, {target, channel}) sends a sound: channel 0 to 3, or -1 for the
// remote holding the pointer. A target it doesn't know plays on the TV.
inline UiSoundRoute pageSoundRoute(const std::string& target, int channel)
{
    UiSoundRoute route;
    if (!uiSoundTargetNamed(target, route.target))
        route.target = UiSoundTarget::Tv;
    if (channel >= 0) {
        route.remote = UiRemote::Channel;
        route.channel = static_cast<int8_t>(channel > 127 ? 127 : channel);
    } else
        route.remote = UiRemote::Pointer;
    return route;
}

class UiSoundRoutes {
public:
    void set(UiAction action, UiSoundRoute route)
    {
        if (action < UiAction::Count)
            m_routes[static_cast<size_t>(action)] = route;
    }
    UiSoundRoute route(UiAction action) const
    {
        return action < UiAction::Count ? m_routes[static_cast<size_t>(action)] : UiSoundRoute();
    }
    // Whether any action goes to a remote, so the speakers should be on.
    bool anyRemote() const
    {
        for (const UiSoundRoute& route : m_routes) {
            if (route.remoteToo())
                return true;
        }
        return false;
    }
    void clear() { m_routes.fill(UiSoundRoute()); }

private:
    std::array<UiSoundRoute, static_cast<size_t>(UiAction::Count)> m_routes { };
};

} // namespace Present
