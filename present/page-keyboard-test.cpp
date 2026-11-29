// Mac checks for the shared page keyboard: the ask on focus, reopen on a tap and on A, what OK
// types, the Enter that follows, the hold on a page's own focus after an answer, and an empty OK
// on each kind of field. The screen and the view are stand-ins.
//   page-keyboard-test

#include "PageKeyboard.h"

#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

namespace {

int failures = 0;

void check(bool ok, const char* what)
{
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok)
        ++failures;
}

struct Field {
    // The input's type, for the test's own labels.
    std::string type { "text" };
    std::string value;
    std::string placeholder;
    int maxLength { -1 };
    bool password { false };
    bool enterOnOk { false };
};

struct FakeScreen {
    enum class KeyboardAnswer { None, Ok, Cancel };
    std::vector<std::string> calls;
    KeyboardAnswer answer { KeyboardAnswer::None };
    std::string answerText;

    struct KeyboardLook {
        std::string ok;
    };
    // A keyboard asked for on the TV as well ends in ":tv".
    static std::string where(bool tv) { return tv ? ":tv" : ""; }
    void showKeyboard(const std::string& text, const std::string&, int, bool, bool tv) { calls.push_back("show:" + text + where(tv)); }
    void showKeyboard(const std::string& text, const std::string&, int maxLength, bool, bool tv, const KeyboardLook& look)
    {
        calls.push_back("look:" + look.ok + ":" + std::to_string(maxLength) + ":" + text + where(tv));
    }
    bool reopenKeyboard(const std::string& text, const std::string&, int, bool, bool tv, const char* why)
    {
        calls.push_back(std::string("reopen:") + why + ":" + text + where(tv));
        return true;
    }
    void hideKeyboard() { calls.push_back("hide"); }
    KeyboardAnswer keyboardAnswer(std::string& text)
    {
        auto result = answer;
        text = answerText;
        answer = KeyboardAnswer::None;
        return result;
    }
};

struct FakeView {
    bool hasField { true };
    Field field;
    std::string typed { "untouched" };
    int enters { 0 };
    // What the page does on the Enter, such as focusing a field it built again.
    std::function<void()> onEnter;
    // What the page's input handler does when the text goes in.
    std::function<void()> onSet;

    bool focusedTextField(Field& out)
    {
        if (!hasField)
            return false;
        out = field;
        return true;
    }
    bool setTextFieldValue(const std::string& text)
    {
        if (!hasField)
            return false;
        typed = text;
        if (onSet)
            onSet();
        return true;
    }
    bool enterForOk()
    {
        ++enters;
        if (onEnter)
            onEnter();
        return true;
    }
    static bool okSendsEnter(bool fieldEnterOnOk, const std::string& committed) { return fieldEnterOnOk && !committed.empty(); }
};

using Keyboard = Present::PageKeyboard<FakeScreen, FakeView, Field>;

} // namespace

int main()
{
    std::vector<std::string> log;
    auto note = [&log](const std::string& line) { log.push_back(line); };

    {
        FakeScreen screen;
        FakeView view;
        Keyboard keyboard(screen, note);
        Field field;
        field.value = "abc";
        keyboard.focused(field);
        check(screen.calls.size() == 1 && screen.calls[0] == "show:abc", "focus asks for the keyboard");
        check(keyboard.fieldFocused(), "focus is remembered");
        view.field = field;
        check(keyboard.pressA(view), "A on a focused field is taken");
        check(screen.calls.size() == 2 && screen.calls[1] == "reopen:A:abc", "A reopens the keyboard");
        keyboard.tapped(field);
        check(screen.calls.back() == "reopen:tap:abc", "a tap reopens the keyboard");
        keyboard.blurred();
        check(!keyboard.fieldFocused() && screen.calls.back() == "hide", "blur hides the keyboard");
        check(!keyboard.pressA(view), "A after blur is left to the page");
    }
    {
        FakeScreen screen;
        FakeView view;
        Keyboard keyboard(screen, note);
        check(!keyboard.pressA(view), "A with no focus is left to the page");
        Field field;
        keyboard.focused(field);
        view.hasField = false;
        check(!keyboard.pressA(view), "A when the page has no field now is left to the page");
    }
    {
        FakeScreen screen;
        FakeView view;
        Keyboard keyboard(screen, note);
        Field field;
        field.enterOnOk = true;
        keyboard.focused(field);
        screen.answer = FakeScreen::KeyboardAnswer::Ok;
        screen.answerText = "hello";
        keyboard.frame(view);
        check(view.typed == "hello" && view.enters == 0, "OK types the text, no Enter yet");
        keyboard.frame(view);
        check(view.enters == 1, "Enter follows on the next frame");
        keyboard.frame(view);
        check(view.enters == 1, "Enter goes once");
    }
    {
        FakeScreen screen;
        FakeView view;
        Keyboard keyboard(screen, note);
        Field field;
        field.enterOnOk = true;
        keyboard.focused(field);
        screen.answer = FakeScreen::KeyboardAnswer::Ok;
        screen.answerText = "";
        keyboard.frame(view);
        keyboard.frame(view);
        check(view.enters == 0, "OK with nothing typed sends no Enter");
    }
    {
        FakeScreen screen;
        FakeView view;
        Keyboard keyboard(screen, note);
        Field field;
        keyboard.focused(field);
        screen.answer = FakeScreen::KeyboardAnswer::Ok;
        screen.answerText = "x";
        keyboard.frame(view);
        keyboard.frame(view);
        check(view.typed == "x" && view.enters == 0, "a field that takes no Enter gets none");
        log.clear();
        view.hasField = false;
        screen.answer = FakeScreen::KeyboardAnswer::Ok;
        screen.answerText = "y";
        keyboard.frame(view);
        check(log.size() == 1 && log[0].find("no text field has focus") != std::string::npos, "OK with the field gone logs it");
        screen.answer = FakeScreen::KeyboardAnswer::Cancel;
        check(keyboard.frame(view) == FakeScreen::KeyboardAnswer::Cancel, "frame hands back a Cancel");
        check(view.typed == "x", "Cancel types nothing");
    }
    {
        FakeScreen screen;
        FakeView view;
        Keyboard keyboard(screen, note);
        Field field;
        field.value = "draft";
        field.enterOnOk = true;
        keyboard.heldFocus(field);
        check(screen.calls.empty() && keyboard.fieldFocused(), "a held focus brings no keyboard and is remembered");
        view.hasField = false;
        check(!keyboard.ask(view, 500, FakeScreen::KeyboardLook { "Send" }), "ask with no focused field asks nothing");
        view.hasField = true;
        view.field = field;
        check(keyboard.ask(view, 500, FakeScreen::KeyboardLook { "Send" }) && screen.calls.size() == 1 && screen.calls[0] == "look:Send:500:draft",
            "ask brings the keyboard with the look, the length and the field's text");
        screen.answer = FakeScreen::KeyboardAnswer::Ok;
        screen.answerText = "sent";
        check(keyboard.frame(view) == FakeScreen::KeyboardAnswer::Ok && view.typed == "sent", "an OK to an ask types the text");
        check(keyboard.frame(view) == FakeScreen::KeyboardAnswer::None && view.enters == 1, "and presses Enter for a field that takes it");
    }
    {
        // A code field whose input handler moves focus to the next one: the Enter the OK owed
        // isn't sent, to either field.
        FakeScreen screen;
        FakeView view;
        Keyboard keyboard(screen, note);
        Field first;
        Field next;
        next.enterOnOk = true;
        first.enterOnOk = true;
        keyboard.focused(first);
        view.field = first;
        view.onSet = [&] {
            keyboard.blurred();
            view.field = next;
            keyboard.focused(next);
        };
        screen.answer = FakeScreen::KeyboardAnswer::Ok;
        screen.answerText = "4";
        log.clear();
        keyboard.frame(view);
        keyboard.frame(view);
        check(view.typed == "4" && view.enters == 0, "focus moved by the input handler: no Enter");
        bool said = false;
        for (const std::string& line : log)
            said = said || line.find("moved focus while the text went in") != std::string::npos;
        check(said, "focus moved by the input handler: logged");
    }
    {
        // Focus moves after the OK and before the frame that sends its Enter.
        FakeScreen screen;
        FakeView view;
        Keyboard keyboard(screen, note);
        Field field;
        field.enterOnOk = true;
        keyboard.focused(field);
        view.field = field;
        screen.answer = FakeScreen::KeyboardAnswer::Ok;
        screen.answerText = "sent";
        keyboard.frame(view);
        keyboard.blurred();
        keyboard.focused(field);
        keyboard.frame(view);
        check(view.enters == 0, "focus moved before the Enter's frame: no Enter");
    }
    {
        // RedditU's search: the Enter rebuilds the screen and focuses the new search box.
        FakeScreen screen;
        FakeView view;
        Keyboard keyboard(screen, note);
        Field field;
        field.enterOnOk = true;
        keyboard.focused(field);
        view.field = field;
        view.onEnter = [&] { keyboard.blurred(); keyboard.focused(view.field); };
        screen.answer = FakeScreen::KeyboardAnswer::Ok;
        screen.answerText = "cats";
        keyboard.frame(view);
        log.clear();
        keyboard.frame(view);
        check(view.enters == 1 && screen.calls.back() == "hide", "the Enter after OK runs the page's search");
        check(log.size() == 2 && log[0].find("took focus off the text field on its own") != std::string::npos
                && log[1].find("the page focused") != std::string::npos,
            "the page's blur and focus after OK bring no keyboard, and say so");
        check(keyboard.fieldFocused(), "the field it focused is remembered");
        keyboard.inputStarts();
        keyboard.inputEnds(false);
        keyboard.focused(view.field);
        check(screen.calls.back() == "hide", "a loop with no press keeps the hold");
        keyboard.tapped(view.field);
        check(screen.calls.back() == "reopen:tap:", "a tap on the field brings the keyboard back");
        screen.answer = FakeScreen::KeyboardAnswer::Ok;
        screen.answerText = "dogs";
        keyboard.frame(view);
        keyboard.frame(view);
        check(view.enters == 2 && screen.calls.back() == "hide", "the next OK holds the page's focus again");
        check(keyboard.pressA(view) && screen.calls.back() == "reopen:A:", "A on the field brings it back");
    }
    {
        FakeScreen screen;
        FakeView view;
        Keyboard keyboard(screen, note);
        Field field;
        keyboard.focused(field);
        screen.answer = FakeScreen::KeyboardAnswer::Cancel;
        keyboard.frame(view);
        keyboard.focused(field);
        check(screen.calls.size() == 1, "the page's focus after a Cancel brings no keyboard");
        keyboard.inputStarts();
        keyboard.focused(field);
        keyboard.inputEnds(true);
        check(screen.calls.size() == 2 && screen.calls.back() == "show:", "a focus while the app hands the page a touch brings the keyboard");
        screen.answer = FakeScreen::KeyboardAnswer::Cancel;
        keyboard.frame(view);
        keyboard.inputStarts();
        keyboard.inputEnds(true);
        keyboard.focused(field);
        check(screen.calls.size() == 3, "a press ends the hold, and the page's focus after it brings the keyboard");
        keyboard.focused(field);
        check(screen.calls.size() == 4, "with no answer since, every focus brings it");
    }
    {
        setenv("KEYBOARD_FOCUS_HOLD", "0", 1);
        FakeScreen screen;
        FakeView view;
        Keyboard keyboard(screen, note);
        Field field;
        keyboard.focused(field);
        screen.answer = FakeScreen::KeyboardAnswer::Ok;
        screen.answerText = "x";
        keyboard.frame(view);
        keyboard.focused(field);
        check(screen.calls.size() == 2, "KEYBOARD_FOCUS_HOLD=0: the page's focus after OK brings the keyboard");
        unsetenv("KEYBOARD_FOCUS_HOLD");
    }
    for (const char* type : { "text", "search", "tel", "email", "number", "password", "url" }) {
        // An empty OK on an empty field of each kind: nothing typed, nothing pressed.
        FakeScreen screen;
        FakeView view;
        Keyboard keyboard(screen, note);
        Field field;
        field.type = type;
        field.password = field.type == "password";
        field.maxLength = field.type == "tel" ? 0 : -1;
        field.enterOnOk = true;
        view.field = field;
        keyboard.focused(field);
        screen.answer = FakeScreen::KeyboardAnswer::Ok;
        screen.answerText = "";
        bool ok = keyboard.frame(view) == FakeScreen::KeyboardAnswer::Ok;
        keyboard.frame(view);
        std::string what = std::string("an empty OK on an empty ") + type + " field leaves it alone and sends no Enter";
        check(ok && view.typed == "untouched" && view.enters == 0, what.c_str());
    }
    {
        FakeScreen screen;
        FakeView view;
        Keyboard keyboard(screen, note);
        Field field;
        field.value = "555";
        field.type = "tel";
        view.field = field;
        keyboard.focused(field);
        screen.answer = FakeScreen::KeyboardAnswer::Ok;
        screen.answerText = "";
        keyboard.frame(view);
        check(view.typed.empty(), "an empty OK on a field that had text clears it");
        Field empty;
        keyboard.inputStarts();
        keyboard.focused(empty);
        keyboard.inputEnds(true);
        view.field.value = "filled by the page";
        screen.answer = FakeScreen::KeyboardAnswer::Ok;
        screen.answerText = "";
        view.typed = "untouched";
        keyboard.frame(view);
        check(view.typed.empty(), "an empty OK on a field the page filled meanwhile clears it");
    }
    {
        // A focus held for its turn, the way Twitch holds one while its chat box may ask for the
        // GamePad's chat screen: nothing comes, A and a tap still find the field, and the keyboard
        // the app brings after the turn is the page's own, once.
        FakeScreen screen;
        FakeView view;
        Keyboard keyboard(screen, note);
        Field field;
        field.placeholder = "Start chatting!";
        keyboard.heldFocus(field);
        check(screen.calls.empty(), "a held chat box focus brings no keyboard");
        keyboard.focused(field);
        check(screen.calls.size() == 1 && screen.calls[0] == "show:", "focused() after the turn brings the page's keyboard once");
        keyboard.blurred();
        keyboard.heldFocus(field);
        view.field = field;
        check(keyboard.pressA(view) && screen.calls.back() == "reopen:A:", "A on a held field is still the keyboard's when the app lets it through");
        keyboard.blurred();
        check(!keyboard.pressA(view), "after the blur A goes to the page");
    }
    {
        // The controller the input came from. The GamePad keeps the keyboard on the GamePad alone,
        // a Wii Remote or Pro Controller puts it on the TV too, and a click that focuses a field
        // before the loop knows its controller waits for inputEnds.
        FakeScreen screen;
        FakeView view;
        Keyboard keyboard(screen, note);
        Field field;
        field.value = "server";
        view.field = field;
        keyboard.inputStarts();
        keyboard.focused(field);
        check(screen.calls.size() == 1 && screen.calls[0] == "show:server", "with no followInput a focus asks at once, GamePad only");
        keyboard.inputEnds(true);
        keyboard.blurred();
        screen.calls.clear();

        keyboard.followInput();
        keyboard.inputStarts();
        keyboard.focused(field);
        check(screen.calls.empty(), "after followInput a focus during the input waits for inputEnds");
        keyboard.inputFrom(true);
        keyboard.inputEnds(true);
        check(screen.calls.size() == 1 && screen.calls[0] == "show:server:tv", "a remote's focus shows the keyboard on the TV too");
        check(keyboard.pressA(view) && screen.calls.back() == "reopen:A:server:tv", "the remote's A reopens it on the TV too");
        keyboard.tapped(field);
        check(screen.calls.back() == "reopen:tap:server:tv", "a tap with no new controller press keeps the TV");
        check(keyboard.ask(view, 50, FakeScreen::KeyboardLook { "Go" }) && screen.calls.back() == "look:Go:50:server:tv", "the app's own ask follows the TV too");

        keyboard.inputStarts();
        keyboard.pressA(view);
        size_t before = screen.calls.size();
        keyboard.inputFrom(false);
        keyboard.inputEnds(true);
        check(screen.calls.size() == before + 1 && screen.calls.back() == "reopen:A:server", "the GamePad's A puts it back on the GamePad alone");

        keyboard.inputStarts();
        keyboard.focused(field);
        keyboard.blurred();
        keyboard.inputFrom(true);
        keyboard.inputEnds(true);
        check(screen.calls.back() == "hide", "a blur in the same input drops the waiting keyboard");

        keyboard.focused(field);
        check(screen.calls.back() == "show:server:tv", "a focus outside the input asks at once, where the last controller was");
    }
    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
