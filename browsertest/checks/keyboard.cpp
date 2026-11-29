// OK on the system keyboard: the text goes into the focused field, and Enter follows through the
// engine's key path for the fields that take it. The check stands in for the app's answer the way
// each app handles it: Cancel does nothing, OK sets the field's value and presses Enter when the
// field says it takes it and something was typed. The Enter is a go: a textarea gets a keydown and
// a keyup and no typed character, and a form its page left alone is submitted. KEYBOARD_ENTER_ON_OK=0
// stops the Enter, and KEYBOARD_OK_GO=0 brings back the full key press.

#include "browsertest.h"
#include "driver.h"

#include <cstdlib>
#include <string>

namespace browsertest {

namespace {

// What the page's log has for one key event on a field, empty when there isn't one.
std::string keyEvent(Driver& driver, size_t mark, const std::string& field, const char* type)
{
    std::string rest;
    return driver.logged(mark, "ev " + field + " " + type + " ", rest, 1) ? rest : std::string();
}

struct Answered {
    bool focused { false };
    bool typed { false };
    bool enter { false };
    Biscotti::TextField field;
};

// A keyboard's answer for a field of the page: focuses it, then types text and sends Enter the
// way the apps do on OK, or neither on Cancel.
Answered answer(TestView& test, const std::string& id, const std::string& text, bool ok)
{
    Answered result;
    std::string rest;
    if (!test.driver.run("focusField('" + id + "')", "focused ", rest))
        return result;
    result.focused = test.view.focusedTextField(result.field);
    if (!result.focused || !ok)
        return result;
    result.typed = test.view.setTextFieldValue(text);
    result.enter = result.typed && Biscotti::View::okSendsEnter(result.field.enterOnOk, text);
    if (result.enter) {
        test.view.enterForOk();
        idle(0.3);
    } else
        idle(0.1);
    return result;
}

std::string valueOf(TestView& test, const std::string& id)
{
    std::string rest;
    return test.driver.run("fieldValue('" + id + "')", "value ", rest) ? rest : std::string();
}

// How many times the page counted id, 0 when it never did.
int countOf(TestView& test, const std::string& id)
{
    std::string rest;
    if (!test.driver.run("countOf('" + id + "')", "count " + id + " ", rest))
        return -1;
    return atoi(rest.c_str());
}

void keyboard()
{
    beginTest("keyboard");
    unsetenv("KEYBOARD_ENTER_ON_OK");
    unsetenv("KEYBOARD_OK_GO");
    TestView test;
    expect(test.driver.load(testURL("keyboard.html")), "loads", test.driver.failure);
    std::string rest;
    expect(test.driver.logged(0, "keyboard ready", rest, 10), "the page is up");

    // An input: OK types the text and the form submits.
    size_t mark = test.driver.mark();
    auto input = answer(test, "search", "wii u", true);
    expect(input.focused && input.typed && input.enter, "an input takes the text and the Enter");
    expect(test.driver.logged(mark, "submitted ", rest) && rest == "wii u", "OK on the input submits the form with the text", rest);
    expect(keyEvent(test.driver, mark, "search", "keydown") == "Enter Enter 13 true", "the input gets a trusted keydown Enter, key code 13", keyEvent(test.driver, mark, "search", "keydown"));
    expect(keyEvent(test.driver, mark, "search", "keypress") == "Enter Enter 13 true", "and a keypress", keyEvent(test.driver, mark, "search", "keypress"));
    expect(keyEvent(test.driver, mark, "search", "keyup") == "Enter Enter 13 true", "and a keyup", keyEvent(test.driver, mark, "search", "keyup"));

    // Cancel after typing something else leaves the field and the page alone.
    mark = test.driver.mark();
    auto canceled = answer(test, "search", "never", false);
    expect(canceled.focused && !canceled.typed && !canceled.enter, "Cancel types nothing and sends no Enter");
    expect(!test.driver.logged(mark, "submitted ", rest, 0.5), "Cancel doesn't submit the form", rest);
    expect(valueOf(test, "search") == "\"wii u\"", "Cancel leaves the field as it was", valueOf(test, "search"));

    // A chat textarea: enterkeyhint send gets the Enter and no new line.
    mark = test.driver.mark();
    auto chat = answer(test, "chat", "hello", true);
    expect(chat.field.multiline && chat.field.enterOnOk, "enterkeyhint send marks the textarea as taking Enter");
    expect(keyEvent(test.driver, mark, "chat", "keydown") == "Enter Enter 13 true", "the chat box gets a trusted keydown Enter", keyEvent(test.driver, mark, "chat", "keydown"));

    expect(keyEvent(test.driver, mark, "chat", "keyup") == "Enter Enter 13 true", "and a keyup", keyEvent(test.driver, mark, "chat", "keyup"));
    expect(keyEvent(test.driver, mark, "chat", "keypress").empty(), "but no keypress, which would type a line break", keyEvent(test.driver, mark, "chat", "keypress"));
    expect(valueOf(test, "chat") == "\"hello\"", "and the chat box holds the text with no new line", valueOf(test, "chat"));

    // Back out of a chat box: no Enter.
    mark = test.driver.mark();
    answer(test, "chat", "dropped", false);
    expect(keyEvent(test.driver, mark, "chat", "keydown").empty(), "Cancel on the chat box sends no Enter");

    // A one-row textarea with no hint is a search or chat box too.
    auto lone = answer(test, "lone", "one row", true);
    expect(lone.enter, "a rows=1 textarea with no hint takes the Enter");

    // A multi-line textarea: OK is done, so no Enter and no new line.
    mark = test.driver.mark();
    auto plain = answer(test, "plain", "line one", true);
    expect(plain.typed && plain.field.multiline && !plain.field.enterOnOk, "a four-row textarea takes the text but not the Enter");
    expect(valueOf(test, "plain") == "\"line one\"", "and gets no new line", valueOf(test, "plain"));
    expect(keyEvent(test.driver, mark, "plain", "keydown").empty(), "no Enter reached the multi-line textarea");

    // Google's shape: the page's keydown handler takes Enter. It runs once, nothing is typed and the
    // form isn't submitted a second time on top of it.
    mark = test.driver.mark();
    auto google = answer(test, "g", "wii u homebrew", true);
    expect(google.typed && google.enter, "a one-row textarea in a form takes the text and the Enter");
    expect(test.driver.logged(mark, "handler g ", rest) && rest == "1 wii u homebrew", "the page's keydown handler ran once with the text", rest);
    expect(valueOf(test, "g") == "\"wii u homebrew\"", "and no new line was typed", valueOf(test, "g"));
    expect(keyEvent(test.driver, mark, "g", "keypress").empty(), "no keypress reached the box", keyEvent(test.driver, mark, "g", "keypress"));
    expect(countOf(test, "gform") == 0, "a page that handled the keydown gets no form submit on top");

    // The same box with no handler, in a form: the Enter submits it, once, and types nothing.
    mark = test.driver.mark();
    auto bare = answer(test, "bare", "search words", true);
    expect(bare.typed && bare.enter, "a one-row textarea with no handler takes the Enter");
    expect(test.driver.logged(mark, "formsubmit bform ", rest) && rest == "1 search words", "the form submits with the text", rest);
    expect(valueOf(test, "bare") == "\"search words\"", "and no new line was typed", valueOf(test, "bare"));
    idle(0.3);
    expect(countOf(test, "bform") == 1, "the form submitted once", std::to_string(countOf(test, "bform")));

    // A chat box in a form with enterkeyhint send: the same.
    mark = test.driver.mark();
    auto formChat = answer(test, "cform-chat", "hi there", true);
    expect(formChat.enter && test.driver.logged(mark, "formsubmit cform ", rest) && rest == "1 hi there", "an enterkeyhint send box in a form submits it", rest);
    expect(valueOf(test, "cform-chat") == "\"hi there\"", "and holds the text with no new line", valueOf(test, "cform-chat"));

    // An empty OK sends nothing.
    mark = test.driver.mark();
    auto empty = answer(test, "bare", "", true);
    expect(empty.typed && !empty.enter, "OK with nothing typed takes the text and sends no Enter");
    expect(keyEvent(test.driver, mark, "bare", "keydown").empty(), "no key event reached the empty box");
    expect(countOf(test, "bform") == 1, "and the form wasn't submitted again", std::to_string(countOf(test, "bform")));
    expect(valueOf(test, "bare") == "\"\"", "and the box is still empty", valueOf(test, "bare"));
    mark = test.driver.mark();
    auto spaces = answer(test, "search", "  ", true);
    expect(!spaces.enter && !test.driver.logged(mark, "submitted ", rest, 0.5), "white space alone sends no Enter either");

    // A one-row textarea that holds a newline opens the keyboard clean.
    auto stray = answer(test, "stray", "x", false);
    expect(stray.focused && stray.field.enterOnOk && stray.field.value.empty(), "a one-row textarea holding a newline opens with an empty value", stray.field.value);
    // A multi-line one keeps its lines in the field until typed over.
    auto lines = answer(test, "lines", "x", false);
    expect(lines.focused && !lines.field.enterOnOk && lines.field.value == "first\nsecond", "a multi-line textarea reports its lines as they are", lines.field.value);

    // KEYBOARD_OK_GO=0 is the full key press again: the Enter types a line break into a textarea
    // and goes to an empty one.
    setenv("KEYBOARD_OK_GO", "0", 1);
    mark = test.driver.mark();
    auto old = answer(test, "lone", "old way", true);
    expect(old.enter, "KEYBOARD_OK_GO=0 sends the Enter");
    expect(keyEvent(test.driver, mark, "lone", "keypress") == "Enter Enter 13 true", "with a keypress", keyEvent(test.driver, mark, "lone", "keypress"));
    mark = test.driver.mark();
    auto oldEmpty = answer(test, "lone", "", true);
    expect(oldEmpty.enter, "and an empty OK sends it too");
    unsetenv("KEYBOARD_OK_GO");

    // The switch off: the same OK on the input types the text and sends nothing.
    setenv("KEYBOARD_ENTER_ON_OK", "0", 1);
    mark = test.driver.mark();
    auto off = answer(test, "search", "off", true);
    expect(off.typed && !off.enter && !off.field.enterOnOk, "KEYBOARD_ENTER_ON_OK=0 takes the text and no Enter");
    expect(!test.driver.logged(mark, "submitted ", rest, 0.5), "and the form isn't submitted", rest);
    expect(keyEvent(test.driver, mark, "search", "keydown").empty(), "and no key event arrives");
    unsetenv("KEYBOARD_ENTER_ON_OK");
}

CheckSet checks(857, keyboard);

} // namespace

} // namespace browsertest
