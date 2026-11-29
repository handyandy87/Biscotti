// PageRemotes on the Mac over a stand-in for WiimoteInput: what the page sees of each channel, the
// patterns by name, a page's own pulse in milliseconds, and the channels it can name. make
// wiimote-speaker-test runs it.

#include "PageRemotes.h"

#include <cstdio>

using namespace Present;

static int failures = 0;

#define CHECK(condition)                                                    \
    do {                                                                    \
        if (!(condition)) {                                                 \
            std::printf("%s:%d: %s\n", __FILE__, __LINE__, #condition);     \
            ++failures;                                                     \
        }                                                                   \
    } while (0)

struct FakeWiimotes {
    WiimoteInfo infos[4];
    int channel { -9 };
    WiimoteRumbleKind kind { WiimoteRumbleKind::Hover };
    WiimotePulse pulse;
    bool withPulse { false };
    int calls { 0 };

    WiimoteInfo info(int index) { return infos[index]; }
    bool rumble(int index, WiimoteRumbleKind which)
    {
        ++calls;
        channel = index;
        kind = which;
        withPulse = false;
        return true;
    }
    bool rumble(int index, WiimoteRumbleKind which, const WiimotePulse& given)
    {
        rumble(index, which);
        pulse = given;
        withPulse = true;
        return true;
    }
};

static WiimoteInfo connected(WiimoteKind kind, int8_t battery)
{
    WiimoteInfo info;
    info.link = WiimoteLink::Connected;
    info.connected = true;
    info.kind = kind;
    info.battery = battery;
    return info;
}

int main()
{
    FakeWiimotes wiimotes;
    PageRemotes<FakeWiimotes> remotes(wiimotes, true);
    CHECK(remotes.list().empty());

    wiimotes.infos[0] = connected(WiimoteKind::Nunchuk, 3);
    wiimotes.infos[1] = connected(WiimoteKind::Pro, -1);
    wiimotes.infos[1].charging = true;
    wiimotes.infos[2] = connected(WiimoteKind::Remote, 1);
    wiimotes.infos[2].link = WiimoteLink::Away;
    wiimotes.infos[3] = connected(WiimoteKind::None, 2);
    std::vector<Biscotti::RemoteInfo> list = remotes.list();
    // Away and kind-unknown channels aren't listed.
    CHECK(list.size() == 2);
    CHECK(list[0].channel == 0 && list[0].kind == "nunchuk" && list[0].battery == 3 && list[0].rumble && list[0].speaker);
    CHECK(list[1].channel == 1 && list[1].kind == "pro" && list[1].battery == -1 && list[1].charging && !list[1].speaker
        && !list[1].rumble);

    PageRemotes<FakeWiimotes> quiet(wiimotes, false);
    CHECK(!quiet.list()[0].speaker);

    CHECK(remotes.patterns().size() == 4 && remotes.patterns()[0] == "hover");
    CHECK(remotes.rumble(2, "error", 0, 0, 0) && wiimotes.channel == 2 && wiimotes.kind == WiimoteRumbleKind::Error && !wiimotes.withPulse);
    CHECK(remotes.rumble(-1, "connect", 0, 0, 0) && wiimotes.channel == -1 && wiimotes.kind == WiimoteRumbleKind::Connect);
    int calls = wiimotes.calls;
    CHECK(!remotes.rumble(0, "buzz", 0, 0, 0));
    CHECK(!remotes.rumble(4, "hover", 0, 0, 0));
    CHECK(!remotes.rumble(-2, "hover", 0, 0, 0));
    CHECK(wiimotes.calls == calls);

    // A pulse of the page's own, as Select so the gate treats it as an app's.
    CHECK(remotes.rumble(1, "", 40, 60, 2) && wiimotes.withPulse && wiimotes.kind == WiimoteRumbleKind::Select);
    CHECK(wiimotes.pulse.on == 40000 && wiimotes.pulse.off == 60000 && wiimotes.pulse.count == 2);
    CHECK(!remotes.rumble(1, "", 0, 60, 2));
    CHECK(!remotes.rumble(1, "", 40, 60, 0));
    CHECK(wiimotes.calls == calls + 1);
    CHECK(pagePulse(5, -3, 1000).off == 0 && pagePulse(5, -3, 1000).count == 255);

    if (failures) {
        std::printf("page-remotes-test: %d failed\n", failures);
        return 1;
    }
    std::printf("page-remotes-test: ok\n");
    return 0;
}
