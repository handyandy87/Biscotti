// What the GamePad gesture layer asks of a page: a scroll at the finger moves the box under it and
// not the page, a scroll anywhere else moves the page, and an element with touch-action: none or
// data-gamepad-raw, or anything inside one, takes the touch as the mouse.

#include "browsertest.h"
#include "driver.h"

#include <string>

namespace browsertest {

namespace {

void gestures()
{
    beginTest("gestures");

    TestView test;
    size_t mark = test.driver.mark();
    test.driver.load(testURL("gestures.html"));
    std::string rest;
    expect(test.driver.logged(mark, "gestures ready", rest), "the gestures page loads");
    auto& view = test.view;

    // A drag on the box that scrolls on its own.
    Biscotti::ScrollAt atBox { 100, 100, Biscotti::ScrollPhase::Changed, 8 };
    bool moved = view.scroll(0, 40, atBox);
    expect(moved && test.driver.run("console.log('gestures at ' + where())", "gestures at ", rest) && rest == "40 0",
        "a scroll at the finger moves the box under it and not the page", rest);

    // A drag off the box.
    Biscotti::ScrollAt atPage { 100, 300, Biscotti::ScrollPhase::Changed, 8 };
    moved = view.scroll(0, 30, atPage);
    expect(moved && test.driver.run("console.log('gestures at ' + where())", "gestures at ", rest) && rest == "40 30",
        "a scroll at the finger off the box moves the page", rest);

    // The old scroll, with no point, moves the page.
    moved = view.scroll(0, 20);
    expect(moved && test.driver.run("console.log('gestures at ' + where())", "gestures at ", rest) && rest == "40 50",
        "a scroll with no point moves the page", rest);

    // Back at the top, then up again: nothing moves, and the scroll says so.
    view.scroll(0, -50, atPage);
    moved = view.scroll(0, -10, atPage);
    expect(!moved, "a scroll at the finger the page can't take comes back not handled");

    // The page is at 0 again, so the boxes are where the style puts them.
    expect(test.driver.run("console.log('gestures top ' + window.scrollY)", "gestures top ", rest) && rest == "0", "the page is back at the top", rest);
    expect(view.wantsRawPointer(400, 100), "touch-action: none takes the touch as the mouse");
    expect(view.wantsRawPointer(610, 10), "inside data-gamepad-raw takes the touch as the mouse");
    expect(!view.wantsRawPointer(100, 100), "a box that scrolls doesn't take the touch as the mouse");
    expect(!view.wantsRawPointer(100, 300), "the page doesn't take the touch as the mouse");
}

CheckSet checks(856, gestures);

} // namespace

} // namespace browsertest
