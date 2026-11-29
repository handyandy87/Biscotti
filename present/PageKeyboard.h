// The page's text fields and the system keyboard, for every app that hosts a page: which field has
// focus, the ask when one takes it, the ask again for a tap or A on a field that kept focus, and
// what comes back. The Screen, the View and the field type are template parameters so a test can
// drive it with stand-ins; the apps pass Present::Screen, Biscotti::View and Biscotti::TextField.
//
// An OK types the text over the field, and Enter follows on the next frame for a field that takes
// it. A blur or a focus before then, the page's input handler moving to the next field included,
// drops that Enter, so it never goes to a field it wasn't typed into. An OK that leaves an empty field empty types nothing, so the page sees no edit. What's in a
// field stays out of the log, since it can be a password or a server address.
//
// After an OK or a Cancel, a field the page focuses on its own brings no keyboard until the app
// hands the page a touch or a button press: a page that rebuilds its search box on the Enter and
// focuses the new one would otherwise bring the keyboard straight back after every OK. A focus
// made while the app hands the page its input, between inputStarts() and inputEnds(), is the
// user's and brings the keyboard as usual, and so do a tap or A on the field. KEYBOARD_FOCUS_HOLD=0
// turns the hold off.
//
// The keyboard shows on the GamePad, and on the TV too while the last controller pressed was a Wii
// Remote or a Pro Controller, for an app that says which with followInput() and inputFrom().
//
// Provisional.

#pragma once

#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>

namespace Present {

template <class ScreenT, class ViewT, class FieldT>
class PageKeyboard {
public:
    using Log = std::function<void(const std::string&)>;

    PageKeyboard(ScreenT& screen, Log log)
        : m_screen(screen)
        , m_log(std::move(log))
    {
        const char* value = getenv("KEYBOARD_FOCUS_HOLD");
        m_holdOn = !value || strcmp(value, "0");
    }

    // The page's text field took focus: the keyboard comes up, unless the page focused it on its
    // own after the last keyboard closed.
    void focused(const FieldT& field)
    {
        focusMoved();
        m_fieldFocused = true;
        m_enterOnOk = field.enterOnOk;
        m_openedEmpty = field.value.empty();
        if (m_holding && !m_inInput) {
            m_log("keyboard: the page focused a text field after the keyboard closed, no keyboard until a touch or a button");
            return;
        }
        m_holding = false;
        request(field, nullptr);
    }

    // A tap on the field that kept focus after its keyboard closed. A tap while one is up does nothing.
    void tapped(const FieldT& field)
    {
        m_holding = false;
        m_enterOnOk = field.enterOnOk;
        m_openedEmpty = field.value.empty();
        request(field, "tap");
    }

    // The field took focus while the app brings its own keyboard up for it later, with ask().
    void heldFocus(const FieldT& field)
    {
        focusMoved();
        m_fieldFocused = true;
        m_enterOnOk = field.enterOnOk;
        m_openedEmpty = field.value.empty();
    }

    // Around the app handing the page its touches and buttons, once a loop. pressed is whether a
    // touch went down or a button was pressed, which ends a hold after an OK or a Cancel.
    void inputStarts() { m_inInput = true; }
    void inputEnds(bool pressed)
    {
        m_inInput = false;
        if (pressed)
            m_holding = false;
        if (m_waiting) {
            m_waiting = false;
            send(m_waitingField, m_waitingWhy);
        }
    }

    // For an app that calls inputFrom(), once before its first input: a keyboard asked for between
    // inputStarts() and inputEnds() waits for inputEnds(), so a pointer click that focused a field
    // before the loop knew its controller still puts the keyboard where that click came from.
    void followInput() { m_followInput = true; }
    // Which controller the user pressed something on this loop, before inputEnds: true for a Wii
    // Remote or a Pro Controller, false for the GamePad. It stands until another controller
    // presses something.
    void inputFrom(bool tv) { m_tv = tv; }
    bool onTV() const { return m_tv; }

    // The keyboard with look (the Screen's KeyboardLook) and maxLength for the field that has focus,
    // with what it holds. False with no field focused. An OK types over the field and presses Enter
    // as for focused().
    template <class Look>
    bool ask(ViewT& view, int maxLength, const Look& look)
    {
        FieldT field;
        if (!view.focusedTextField(field))
            return false;
        m_fieldFocused = true;
        m_holding = false;
        m_enterOnOk = field.enterOnOk;
        m_openedEmpty = field.value.empty();
        m_screen.showKeyboard(field.value, field.placeholder, maxLength, field.password, m_tv, look);
        return true;
    }

    void blurred()
    {
        if (m_fieldFocused)
            m_log(m_inInput ? "keyboard: the text field lost focus to a touch or a button" : "keyboard: the page took focus off the text field on its own");
        focusMoved();
        m_fieldFocused = false;
        m_waiting = false;
        m_screen.hideKeyboard();
    }

    // A pressed on the page. True when it went to the keyboard, to a field that has focus.
    bool pressA(ViewT& view)
    {
        FieldT field;
        if (!m_fieldFocused || !view.focusedTextField(field))
            return false;
        m_holding = false;
        m_enterOnOk = field.enterOnOk;
        m_openedEmpty = field.value.empty();
        request(field, "A");
        return true;
    }

    // Once a frame, before the engine's iterate. Sends the Enter an OK owes, then takes the answer,
    // which it hands back.
    typename ScreenT::KeyboardAnswer frame(ViewT& view)
    {
        if (m_pressEnter) {
            m_pressEnter = false;
            view.enterForOk();
        }
        std::string typed;
        auto answer = m_screen.keyboardAnswer(typed);
        if (answer == ScreenT::KeyboardAnswer::None)
            return answer;
        m_holding = m_holdOn;
        if (answer != ScreenT::KeyboardAnswer::Ok)
            return answer;
        FieldT field;
        bool typedIn;
        // The field the keyboard answered for. The page's input events can focus another one.
        bool enterOnOk = m_enterOnOk;
        unsigned movesBefore = m_focusMoves;
        if (typed.empty() && m_openedEmpty && view.focusedTextField(field) && field.value.empty()) {
            typedIn = true;
            m_log("keyboard: OK on an empty field with nothing typed, the field is left alone");
        } else
            typedIn = view.setTextFieldValue(typed);
        bool moved = m_focusMoves != movesBefore;
        m_pressEnter = typedIn && !moved && ViewT::okSendsEnter(enterOnOk, typed);
        if (typedIn && moved && ViewT::okSendsEnter(enterOnOk, typed))
            m_log("keyboard: the page moved focus while the text went in, no Enter");
        if (!typedIn)
            m_log("keyboard: OK, but no text field has focus now");
        return answer;
    }

    bool fieldFocused() const { return m_fieldFocused; }

private:
    // A blur or a focus: an Enter still owed is dropped.
    void focusMoved()
    {
        ++m_focusMoves;
        if (m_pressEnter) {
            m_pressEnter = false;
            m_log("keyboard: focus moved before the Enter an OK owed, no Enter");
        }
    }
    // why is null for a focus, which shows the keyboard, and names the input for a reopen.
    void request(const FieldT& field, const char* why)
    {
        if (m_followInput && m_inInput) {
            m_waiting = true;
            m_waitingField = field;
            m_waitingWhy = why;
            return;
        }
        send(field, why);
    }
    void send(const FieldT& field, const char* why)
    {
        if (why)
            m_screen.reopenKeyboard(field.value, field.placeholder, field.maxLength, field.password, m_tv, why);
        else
            m_screen.showKeyboard(field.value, field.placeholder, field.maxLength, field.password, m_tv);
    }

    ScreenT& m_screen;
    Log m_log;
    bool m_fieldFocused { false };
    bool m_enterOnOk { false };
    bool m_pressEnter { false };
    unsigned m_focusMoves { 0 };
    // Whether the field the keyboard was last asked for was empty then.
    bool m_openedEmpty { false };
    // KEYBOARD_FOCUS_HOLD, whether a page's own focus waits after an answer, and whether one is waiting.
    bool m_holdOn { true };
    bool m_holding { false };
    bool m_inInput { false };
    // followInput(), and whether the last controller inputFrom() named was a TV one.
    bool m_followInput { false };
    bool m_tv { false };
    // A keyboard asked for during the input, for inputEnds().
    bool m_waiting { false };
    FieldT m_waitingField;
    const char* m_waitingWhy { nullptr };
};

} // namespace Present
