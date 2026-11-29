// FieldTap on the Mac: which clicks are a tap on the text field that already has focus. make
// field-tap-test runs it.

#include "FieldTap.h"

#include <cstdio>

using Biscotti::FieldTap;

static int failures = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);   \
            ++failures;                                                           \
        }                                                                         \
    } while (0)

constexpr uintptr_t A = 0x1000;
constexpr uintptr_t B = 0x2000;

// The first tap focuses the field, which is reported as a focus. The tap after the keyboard
// closed finds the field focused already.
static void firstAndSecondTap()
{
    FieldTap tap;
    tap.down(0);
    tap.focusChanged();
    CHECK(!tap.up(A, true));
    tap.down(A);
    CHECK(tap.up(A, true));
}

// Twitch's chat box: the first tap is a focus, which the page's own start() answers. With the box
// still focused after the chat screen went (the GamePad went away, no blur), the next tap is a tap
// report, which the app turns into the chat screen. After Back to stream's blur it's a focus again.
static void chatBoxTaps()
{
    FieldTap tap;
    tap.down(0);
    tap.focusChanged();
    CHECK(!tap.up(A, true));
    tap.down(A);
    CHECK(tap.up(A, true));
    tap.focusChanged();
    tap.down(0);
    tap.focusChanged();
    CHECK(!tap.up(A, true));
}

static void outsideTheField()
{
    FieldTap tap;
    tap.down(A);
    CHECK(!tap.up(A, false));
}

// A page that keeps focus on its field when something else is tapped isn't a tap on the field.
static void pageKeepsFocus()
{
    FieldTap tap;
    tap.down(A);
    CHECK(!tap.up(A, false));
    tap.down(A);
    CHECK(tap.up(A, true));
}

static void focusMovesAway()
{
    FieldTap tap;
    tap.down(A);
    tap.focusChanged();
    CHECK(!tap.up(0, false));
}

static void focusMovesAwayAndBack()
{
    FieldTap tap;
    tap.down(A);
    tap.focusChanged();
    tap.focusChanged();
    CHECK(!tap.up(A, true));
}

static void focusMovesToAnotherField()
{
    FieldTap tap;
    tap.down(A);
    tap.focusChanged();
    CHECK(!tap.up(B, true));
}

static void noFieldFocused()
{
    FieldTap tap;
    tap.down(0);
    CHECK(!tap.up(0, true));
    CHECK(!tap.up(A, true));
}

static void upWithoutDown()
{
    FieldTap tap;
    CHECK(!tap.up(A, true));
    tap.down(A);
    CHECK(tap.up(A, true));
    CHECK(!tap.up(A, true));
}

// Two taps in a row are two reports. The app's keyboard ignores the second while the first is up.
static void rapidDoubleTap()
{
    FieldTap tap;
    for (int i = 0; i < 2; ++i) {
        tap.down(A);
        CHECK(tap.up(A, true));
    }
}

// The field is focused when the tap goes down and another one when it comes up.
static void fieldChangesUnderTheTap()
{
    FieldTap tap;
    tap.down(A);
    CHECK(!tap.up(B, true));
}

static void leaveCancels()
{
    FieldTap tap;
    tap.down(A);
    tap.cancel();
    CHECK(!tap.up(A, true));
}

// Focus changes before the pointer goes down don't count against it.
static void earlierFocusChanges()
{
    FieldTap tap;
    tap.focusChanged();
    tap.focusChanged();
    tap.down(A);
    CHECK(tap.up(A, true));
}

int main()
{
    firstAndSecondTap();
    outsideTheField();
    pageKeepsFocus();
    focusMovesAway();
    focusMovesAwayAndBack();
    focusMovesToAnotherField();
    noFieldFocused();
    upWithoutDown();
    rapidDoubleTap();
    fieldChangesUnderTheTap();
    leaveCancels();
    earlierFocusChanges();
    chatBoxTaps();
    if (failures) {
        std::printf("field-tap-test: %d failed\n", failures);
        return 1;
    }
    std::printf("field-tap-test: all passed\n");
    return 0;
}
