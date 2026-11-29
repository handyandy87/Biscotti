// Mac checks for UiSoundActions.h: every action has a name and an archive event but the silent
// touch-down, names find their action, the switches parse, the gate throttles repeats and holds
// everything while muted or in the HOME release, a finger on a page gives TouchOn, Decide and
// Cancel, and keys give sounds only when the page used them.

#include "UiSoundActions.h"

#include <cstdio>
#include <cstring>
#include <set>
#include <string>

using namespace Present;

static int failures = 0;

#define CHECK(condition)                                                    \
    do {                                                                    \
        if (!(condition)) {                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); \
            ++failures;                                                     \
        }                                                                   \
    } while (0)

static void actionTable()
{
    std::set<std::string> names;
    for (int index = 0; index < static_cast<int>(UiAction::Count); ++index) {
        UiAction action = static_cast<UiAction>(index);
        CHECK(strlen(uiActionName(action)) > 0);
        // Every action but the silent touch-down has an archive event.
        CHECK(action == UiAction::TouchOn ? !uiActionSounds(action) : strncmp(uiActionEvent(action), "SE_", 3) == 0);
        CHECK(uiActionSounds(action) == (action != UiAction::TouchOn));
        CHECK(uiActionNamed(uiActionName(action)) == action);
        names.insert(uiActionName(action));
    }
    CHECK(names.size() == static_cast<size_t>(UiAction::Count));
    CHECK(uiActionNamed("TouchOn") == UiAction::Count);
    CHECK(uiActionNamed("") == UiAction::Count);
    CHECK(uiActionNamed("SE_CMN_TOUCH_ON") == UiAction::Count);
    // touchOn keeps its name with no event.
    CHECK(uiActionNamed("touchOn") == UiAction::TouchOn);
    CHECK(!strcmp(uiActionEvent(UiAction::TouchOn), ""));
    CHECK(!strcmp(uiActionEvent(UiAction::Decide), "SE_SF_DECIDE_TOUCHOFF"));
    CHECK(!strcmp(uiActionEvent(UiAction::Enter), "SE_SF_DECIDE_TOUCHOFF"));
    CHECK(!strcmp(uiActionEvent(UiAction::Back), "SE_SF_CANCEL_TOUCHOFF"));
    CHECK(!strcmp(uiActionEvent(UiAction::Cancel), "SE_CMN_TOUCH_CANCEL"));
    CHECK(!strcmp(uiActionEvent(UiAction::Select), "SE_CMN_DPD_SELECT"));
    CHECK(!strcmp(uiActionEvent(UiAction::ScrollTick), "SE_BAR_SCROLL"));
    CHECK(!strcmp(uiActionEvent(UiAction::ScrollEnd), "SE_BAR_SCROLL_END"));
    CHECK(!strcmp(uiActionEvent(UiAction::FavoriteSet), "SE_SF_FAV_TOUCHOFF"));
    CHECK(!strcmp(uiActionEvent(UiAction::FavoriteUnset), "SE_SF_DELTAB_TOUCHOFF"));
    CHECK(!strcmp(uiActionEvent(UiAction::Next), "SE_SF_NEXT"));
    CHECK(!strcmp(uiActionEvent(UiAction::Previous), "SE_SF_PREV"));
    // The tab and close actions, by name as a page asks for them.
    CHECK(uiActionNamed("tab") == UiAction::Tab);
    CHECK(uiActionNamed("close") == UiAction::Close);
    CHECK(!strcmp(uiActionEvent(UiAction::Tab), "SE_SF_TAB_TOUCHOFF"));
    CHECK(!strcmp(uiActionEvent(UiAction::Close), "SE_SF_DELTAB_TOUCHOFF"));
    CHECK(!strcmp(uiActionName(UiAction::Count), ""));
    CHECK(!uiActionSounds(UiAction::Count));
}

static void switches()
{
    UiSoundSwitches unset = parseUiSoundSwitches(nullptr, nullptr);
    CHECK(unset.on && unset.volume == 1 && unset.note.empty());
    // An app that starts muted: unset and anything odd stay off, 1 turns on, 0 stays off.
    UiSoundSwitches muted = parseUiSoundSwitches(nullptr, nullptr, false);
    CHECK(!muted.on && muted.note.empty());
    CHECK(!parseUiSoundSwitches("", nullptr, false).on);
    CHECK(parseUiSoundSwitches("1", nullptr, false).on);
    CHECK(!parseUiSoundSwitches("0", nullptr, false).on);
    UiSoundSwitches oddMuted = parseUiSoundSwitches("on", nullptr, false);
    CHECK(!oddMuted.on && oddMuted.note == "UI_SOUNDS=on isn't 0 or 1, so off");
    CHECK(!parseUiSoundSwitches("0", nullptr).on);
    CHECK(parseUiSoundSwitches("1", nullptr).on);
    CHECK(parseUiSoundSwitches("", "").on);
    UiSoundSwitches odd = parseUiSoundSwitches("off", nullptr);
    CHECK(odd.on && odd.note == "UI_SOUNDS=off isn't 0 or 1, so on");
    CHECK(parseUiSoundSwitches(nullptr, "50").volume == 0.5f);
    CHECK(parseUiSoundSwitches(nullptr, "0").volume == 0);
    UiSoundSwitches loud = parseUiSoundSwitches(nullptr, "150");
    CHECK(loud.volume == 1 && loud.note == "UI_SOUNDS_VOLUME=150 isn't 0 to 100, so 100");
    UiSoundSwitches both = parseUiSoundSwitches("x", "y");
    CHECK(both.on && both.volume == 1 && both.note.find("; ") != std::string::npos);
}

static void gate()
{
    UiSoundGate gate;
    CHECK(gate.allow(UiAction::TouchOn, 0));
    CHECK(!gate.allow(UiAction::TouchOn, 10));
    CHECK(gate.allow(UiAction::Decide, 10));
    CHECK(gate.allow(UiAction::TouchOn, 10 + UiSoundGate::kRestMs));
    // A held D-pad repeats every 50 ms or so: every other one ticks.
    CHECK(gate.allow(UiAction::Select, 1000));
    CHECK(!gate.allow(UiAction::Select, 1050));
    CHECK(gate.allow(UiAction::Select, 1100));
    CHECK(!gate.allow(UiAction::Count, 5000));
    gate.setMuted(true);
    CHECK(!gate.allow(UiAction::Back, 5000));
    gate.setMuted(false);
    CHECK(gate.allow(UiAction::Back, 5000));
    gate.setHeld(true);
    CHECK(!gate.allow(UiAction::Enter, 6000));
    gate.setHeld(false);
    CHECK(gate.allow(UiAction::Enter, 6000));
}

static void pageTouches()
{
    PageTouchSounds touch;
    // Lands on a link, lifts on it.
    CHECK(touch.down(7, 100, 100) == UiAction::TouchOn);
    CHECK(touch.move(7, 104, 98) == UiAction::Count);
    CHECK(touch.up(7, 104, 98) == UiAction::Decide);
    // Lands on plain text: nothing at all.
    CHECK(touch.down(0, 100, 100) == UiAction::Count);
    CHECK(touch.move(0, 300, 100) == UiAction::Count);
    CHECK(touch.up(0, 300, 100) == UiAction::Count);
    // Slides onto another control: one Cancel, and nothing on the lift.
    CHECK(touch.down(7, 100, 100) == UiAction::TouchOn);
    CHECK(touch.move(9, 110, 100) == UiAction::Cancel);
    CHECK(touch.move(7, 100, 100) == UiAction::Count);
    CHECK(touch.up(7, 100, 100) == UiAction::Count);
    // Lifts off it with no move between.
    CHECK(touch.down(7, 100, 100) == UiAction::TouchOn);
    CHECK(touch.up(0, 100, 100) == UiAction::Cancel);
    // A drag past the slop scrolls, so it's off even with the same element under the finger.
    CHECK(touch.down(7, 100, 100) == UiAction::TouchOn);
    CHECK(touch.move(7, 100, 100 + PageTouchSounds::kSlop + 1) == UiAction::Cancel);
    CHECK(touch.up(7, 100, 100) == UiAction::Count);
    // And coming back after a drag doesn't make the lift a Decide.
    CHECK(touch.down(7, 100, 100) == UiAction::TouchOn);
    CHECK(touch.up(7, 100 + PageTouchSounds::kSlop + 1, 100) == UiAction::Cancel);
}

static void keys()
{
    CHECK(pageKeySound(PageKey::Down, true) == UiAction::Select);
    CHECK(pageKeySound(PageKey::Left, true) == UiAction::Select);
    CHECK(pageKeySound(PageKey::Down, false) == UiAction::Count);
    CHECK(pageKeySound(PageKey::Enter, true) == UiAction::Enter);
    CHECK(pageKeySound(PageKey::Enter, false) == UiAction::Count);
    CHECK(pageKeySound(PageKey::Back, true) == UiAction::Back);
    CHECK(pageKeySound(PageKey::Other, true) == UiAction::Count);
    CHECK(pageKeySound(PageKey::PageDown, true) == UiAction::ScrollTick);
    CHECK(pageKeySound(PageKey::PageUp, false) == UiAction::ScrollEnd);
    UiSoundGate gate;
    CHECK(gate.allow(UiAction::ScrollEnd, 0));
    CHECK(!gate.allow(UiAction::ScrollEnd, 100));
    CHECK(gate.allow(UiAction::ScrollEnd, UiSoundGate::kScrollEndRestMs));
}

int main()
{
    actionTable();
    switches();
    gate();
    pageTouches();
    keys();
    if (failures) {
        fprintf(stderr, "ui-sound-actions-test: %d failed\n", failures);
        return 1;
    }
    printf("ui-sound-actions-test: ok\n");
    return 0;
}
