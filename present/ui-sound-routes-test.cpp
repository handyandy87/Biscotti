// UiSoundRoutes on the Mac: the default of the TV alone, each way of naming the remote, the TV
// standing in when no speaker can take the sound, the app's mute, and the page's target names.
// make ui-sounds-test runs it.

#include "UiSoundRoutes.h"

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

static bool is(UiSoundOut out, bool tv, uint8_t remotes)
{
    return out.tv == tv && out.remotes == remotes;
}

int main()
{
    UiSoundRoutes routes;
    CHECK(!routes.anyRemote());
    for (int action = 0; action < static_cast<int>(UiAction::Count); ++action)
        CHECK(routes.route(static_cast<UiAction>(action)).target == UiSoundTarget::Tv);
    // TV only ignores the remotes altogether.
    CHECK(is(uiSoundOut(routes.route(UiAction::Select), 0, 0, 0xf, false), true, 0));

    routes.set(UiAction::Select, { UiSoundTarget::Both, UiRemote::Pointer, 0 });
    routes.set(UiAction::Back, { UiSoundTarget::Remote, UiRemote::Source, 0 });
    routes.set(UiAction::Error, { UiSoundTarget::Remote, UiRemote::All, 0 });
    routes.set(UiAction::Enter, { UiSoundTarget::Remote, UiRemote::Channel, 2 });
    routes.set(UiAction::Count, { UiSoundTarget::Remote, UiRemote::All, 0 });
    CHECK(routes.anyRemote());

    // Both, to the pointer's owner.
    CHECK(is(uiSoundOut(routes.route(UiAction::Select), 3, 1, 0xf, false), true, 0x2));
    // No pointer: the TV alone.
    CHECK(is(uiSoundOut(routes.route(UiAction::Select), 3, -1, 0xf, false), true, 0));
    // The remote that pressed; with none, the pointer's owner.
    CHECK(is(uiSoundOut(routes.route(UiAction::Back), 3, 1, 0xf, false), false, 0x8));
    CHECK(is(uiSoundOut(routes.route(UiAction::Back), -1, 1, 0xf, false), false, 0x2));
    // A GamePad press with no pointer anywhere: the TV stands in.
    CHECK(is(uiSoundOut(routes.route(UiAction::Back), -1, -1, 0xf, false), true, 0));
    // Every remote whose speaker is on.
    CHECK(is(uiSoundOut(routes.route(UiAction::Error), -1, -1, 0x5, false), false, 0x5));
    // By channel, on or not.
    CHECK(is(uiSoundOut(routes.route(UiAction::Enter), 0, 0, 0x4, false), false, 0x4));
    CHECK(is(uiSoundOut(routes.route(UiAction::Enter), 0, 0, 0x3, false), true, 0));
    // Out-of-range channels name nothing.
    CHECK(is(uiSoundOut({ UiSoundTarget::Remote, UiRemote::Channel, 7 }, 0, 0, 0xf, false), true, 0));
    CHECK(is(uiSoundOut(routes.route(UiAction::Back), 9, -1, 0xf, false), true, 0));
    // Muted by the app: the remote gets nothing, and a remote-only sound plays nowhere.
    CHECK(is(uiSoundOut(routes.route(UiAction::Back), 0, 0, 0x1, true), false, 0));
    CHECK(is(uiSoundOut(routes.route(UiAction::Select), 0, 0, 0x1, true), true, 0));

    UiSoundTarget target = UiSoundTarget::Tv;
    CHECK(uiSoundTargetNamed("remote", target) && target == UiSoundTarget::Remote);
    CHECK(uiSoundTargetNamed("both", target) && target == UiSoundTarget::Both);
    CHECK(uiSoundTargetNamed("tv", target) && target == UiSoundTarget::Tv);
    CHECK(!uiSoundTargetNamed("Remote", target));
    CHECK(!uiSoundTargetNamed("", target));

    // The page's play(name, {target, channel}).
    UiSoundRoute page = pageSoundRoute("remote", 2);
    CHECK(page.target == UiSoundTarget::Remote && page.remote == UiRemote::Channel && page.channel == 2);
    page = pageSoundRoute("both", -1);
    CHECK(page.target == UiSoundTarget::Both && page.remote == UiRemote::Pointer);
    page = pageSoundRoute("speaker", 0);
    CHECK(page.target == UiSoundTarget::Tv);
    CHECK(is(uiSoundOut(pageSoundRoute("remote", 400), 0, 0, 0xf, false), true, 0));

    routes.clear();
    CHECK(!routes.anyRemote());

    if (failures) {
        std::printf("ui-sound-routes-test: %d failed\n", failures);
        return 1;
    }
    std::printf("ui-sound-routes-test: ok\n");
    return 0;
}
