// The system keyboard's asks and answers, apart from swkbd so a test can drive them with a
// stand-in. Any thread asks for the keyboard, hides it, feeds it the GamePad and takes its answer,
// all under the owner's lock. The frames run it once each with the keyboard itself, taking the lock
// only to read and write what the other threads see.
//
// Every ask gets one answer, Ok or Cancel, unless a hide or a newer ask comes first. An Appear that
// fails, or one swkbd takes but never shows, is answered Cancel. A new ask waits for the last
// keyboard to finish going, and a hide keeps its place in line with the asks. The keyboard has the
// GamePad from the ask until it's hidden again, or for 2 s after it closed. A close during the
// fade-in waits for the fade to end before it sends the keyboard away, and one that stays up gets
// a few more Disappears. Each frame swkbd shows runs its calc, so what Screen draws is never stale.
//
// B is swkbd's backspace and never closes the keyboard. Its back arrow answers Cancel, and Enter
// and its OK or Send key answer Ok.
//
// A keys-only ask swkbd refuses, or takes and never shows, gets the input form in its place, and
// so does every keys-only ask after that.
//
// What goes to swkbd is cleaned first, KeyboardText.h: a field holding a newline would otherwise
// answer OK on the first frame and send swkbd away before it came up, which it panics on. An OK
// with the text the field had, cleaned and not touched since, answers with the field's own text, so
// a multi-line field isn't flattened by pressing OK.
//
// While the keys alone show for an ask with an edge, touches that start above it are the app's,
// TouchSplit.h, and the keyboard runs on the sample with no finger on it.

#pragma once

#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "KeyboardText.h"
#include "SwkbdKeys.h"
#include "TouchSplit.h"

namespace Present {

struct KeyboardAsk {
    // What the field holds and what it shows while empty, UTF-8.
    std::string text;
    std::string hint;
    // In characters, -1 for none.
    int maxLength { -1 };
    bool password { false };
    // On the TV too, not only the GamePad.
    bool tv { false };
    // The OK button's label, empty for the keyboard's own.
    std::string ok;
    bool selectText { false };
    bool copyPaste { false };
    // The keyboard's word prediction row, never for a password.
    bool predict { false };
    // Hand out the text as it's typed, not only at OK.
    bool live { false };
    // Only the keys at the bottom of the GamePad, with what's under them showing above, so the
    // page's own field shows the text. The input form instead once swkbd refuses the keys alone.
    bool keysOnly { false };
    // With the keys alone up, their top edge in GamePad pixels (854x480): a touch that starts
    // above it goes to the app. 0 for none, when the keyboard takes every touch.
    int keysTop { 0 };
    // Buttons, VPADStatus::hold's bits, that go to the app and never to the keyboard. B is never
    // one of them.
    uint32_t reservedButtons { 0 };
};

class KeyboardFlow {
public:
    // Times are milliseconds on the owner's clock.
    // Nothing fed for this long while the keyboard is up starves it.
    static constexpr int64_t kStarved = 100;
    // An ask waits this long for the last keyboard to go, then it's answered Cancel.
    static constexpr int64_t kWaitForHidden = 2000;
    // An Appear swkbd took that still shows nothing after this long is answered Cancel, and so is a
    // keyboard that shows and then stays hidden this long with no answer.
    static constexpr int64_t kShowWithin = 1000;
    // A keyboard going away gives the GamePad back after this long even if it isn't gone.
    static constexpr int64_t kGoneWithin = 2000;
    // A keyboard still up this long after a Disappear gets another, at most kResends more in all.
    static constexpr int64_t kResendEvery = 500;
    static constexpr int kResends = 3;
    // swkbd's GetStateInputForm: gone, fading in and up.
    static constexpr int kHidden = 0;
    static constexpr int kFadeIn = 1;
    static constexpr int kVisible = 2;
    // VPAD_BUTTON_B, swkbd's backspace. It stays the keyboard's even when an ask reserves it.
    static constexpr uint32_t kBackspace = 0x4000;

    enum class Answer {
        None,
        Ok,
        Cancel,
    };

    // Everything down to frame() is under the owner's lock, from any thread.

    // Whether the frames read the GamePad themselves while nothing feeds the keyboard.
    void setOwnReads(bool on) { m_ownReads = on; }

    // Whether asks are cleaned before swkbd gets them. On until the owner turns it off.
    void setSanitize(bool on) { m_sanitize = on; }

    // Whether an ask's keysTop splits the touches. On until the owner turns it off.
    void setSplit(bool on) { m_splitOn = on; }

    void ask(const KeyboardAsk& request)
    {
        m_request = request;
        m_requestOriginal = request.text;
        m_requestChanges = { };
        m_requestOther = { };
        if (m_sanitize) {
            m_request.text = keyboardText(request.text, request.maxLength, &m_requestChanges);
            KeyboardTextChanges hint, ok;
            m_request.hint = keyboardText(request.hint, -1, &hint);
            m_request.ok = keyboardText(request.ok, -1, &ok);
            m_requestOther.controls = hint.controls + ok.controls;
            m_requestOther.invalid = hint.invalid + ok.invalid;
        }
        ++m_asked;
        m_typedFresh = false;
        // An answer still waiting was for an older ask.
        m_answer = Answer::None;
        m_answerText.clear();
    }

    enum class Reopen {
        // The keyboard is asked for.
        Asked,
        // One is up for an earlier ask, or an ask no frame has taken yet is waiting to bring one up.
        Up,
        // The last keyboard's answer hasn't been taken, and a new ask would drop it.
        Answer,
    };

    // ask for a tap or A on a field the keyboard was closed for. It does nothing while a keyboard is
    // up or on its way up, so a second tap doesn't take it down and bring it back.
    // One on its way down, or already hidden by dismiss, is asked after as usual.
    Reopen askAgain(const KeyboardAsk& request)
    {
        if (m_answer != Answer::None)
            return Reopen::Answer;
        if (pending() || m_upShownId > m_dismissed)
            return Reopen::Up;
        ask(request);
        return Reopen::Asked;
    }

    // Closes the keyboard for every ask so far, with no answer. why goes in the log.
    void dismiss(const char* why)
    {
        m_dismissed = m_asked;
        m_dismissWhy = why;
        m_typedFresh = false;
        m_answer = Answer::None;
        m_answerText.clear();
    }

    // For the keys alone, once they show: text put in at the end of what's typed, or in place of
    // all of it while it's selected, and all of it selected. Dropped when they aren't up.
    void paste(std::string text)
    {
        m_paste = std::move(text);
        m_pasteAsked = true;
    }
    void selectAll() { m_selectAllAsked = true; }
    // Whether the keys alone are showing, and whether all their text is selected, which lasts
    // until it changes, something is pasted or they go. As of the last frame.
    bool keysUp() const { return m_keysUp; }
    bool keysSelected() const { return m_keysSelected; }

    // Whether the last sample fed hasn't been run by the frames yet.
    bool fresh() const { return m_fresh; }

    enum class Owner {
        App,
        Keyboard,
    };

    // A GamePad sample from the app: whether it's touched, where in GamePad pixels (854x480), and
    // the buttons it holds, presses or releases. Keyboard while the keyboard has the sample, when
    // the app leaves it alone. App while no keyboard is busy, for a touch that started above the
    // keys' edge, which the keyboard then runs on with no finger on it, and for a sample with a
    // reserved button and no touch of the keyboard's.
    Owner fed(bool touched, int x, int y, uint32_t buttons, int64_t now)
    {
        m_fedAt = now;
        m_fresh = true;
        ++m_fedCount;
        auto touch = m_split.feed(touched, x, y, m_splitOn ? m_keysTop : 0);
        if (touched && touch != TouchSplit::Owner::App)
            ++m_touchedCount;
        if (!busy() || touch == TouchSplit::Owner::App)
            return Owner::App;
        if (touch == TouchSplit::Owner::None && (buttons & reservedButtons()))
            return Owner::App;
        return Owner::Keyboard;
    }

    // The buttons that go to the app, for what's asked for, up or going.
    uint32_t reservedButtons() const { return (pending() ? m_request.reservedButtons : m_reserved) & ~kBackspace; }
    // A sample's buttons as the keyboard gets them.
    uint32_t keyboardButtons(uint32_t buttons) const { return buttons & ~reservedButtons(); }
    // The touches split so far, for the log.
    const TouchSplit& split() const { return m_split; }

    // Asked for and not dealt with yet, up, or on its way down.
    bool busy() const { return pending() || m_shown; }

    // The newest ask's answer, handed out once.
    Answer answer(std::string& text)
    {
        auto answer = std::exchange(m_answer, Answer::None);
        if (answer == Answer::Ok)
            text = std::move(m_answerText);
        m_answerText.clear();
        return answer;
    }

    // Once a frame, on the frames' thread. keyboard is swkbd or a stand-in with:
    //   uint32_t take(bool fresh)    under the lock: this frame's sample from the app, with its
    //                                presses and releases cleared when it isn't fresh. Returns
    //                                the buttons held.
    //   bool read(uint32_t& hold, bool& touched)   a sample the frames read off the GamePad, in
    //                                place of the app's. False when there's none.
    //   void lift()                  the sample with no finger on it and no button held, what
    //                                was held released
    //   bool appear(const KeyboardAsk&)    the input form
    //   bool appearKeys(const KeyboardAsk&)    the keys alone
    //   void disappear(), int state(), void calc(), bool decidedOk(), bool decidedCancel(),
    //   std::string text()           for whichever of the two came up last
    //   int paste(const std::string&, bool replace), int selectAll()   on the keys alone: text in
    //                                at the end or in place of all, and all selected. Each
    //                                returns the units it put in or selected.
    // The text of a live ask since it last changed, under the owner's lock. True once per change,
    // and never after the answer for that ask.
    bool typed(std::string& text)
    {
        if (!m_typedFresh)
            return false;
        m_typedFresh = false;
        text = m_typed;
        return true;
    }

    // How often a live ask reads the keyboard's text.
    static constexpr int64_t kLiveEvery = 100;

    template<typename Keyboard>
    void frame(int64_t now, Keyboard& keyboard, std::mutex& lock)
    {
        KeyboardAsk request;
        std::string original;
        KeyboardTextChanges textChanges, otherChanges;
        uint64_t asking = 0;
        std::string closing;
        int64_t fedAt = 0;
        uint64_t fedCount = 0;
        uint64_t touchedCount = 0;
        bool ownReads = false;
        uint32_t appTouches = 0;
        bool pasting = false;
        std::string pasted;
        bool selecting = false;
        {
            std::lock_guard<std::mutex> locker(lock);
            pasting = std::exchange(m_pasteAsked, false);
            pasted = std::move(m_paste);
            m_paste.clear();
            selecting = std::exchange(m_selectAllAsked, false);
            if (m_asked > m_taken && m_asked <= m_dismissed) {
                line("keyboard: closed %s before it came up", m_dismissWhy.c_str());
                m_taken = m_asked;
            } else if (m_asked > m_taken) {
                request = m_request;
                original = m_requestOriginal;
                textChanges = m_requestChanges;
                otherChanges = m_requestOther;
                asking = m_asked;
            }
            if (m_up && m_upId <= m_dismissed)
                closing = m_dismissWhy;
            else if (m_up && m_asked > m_upId)
                closing = "for the next one";
            keyboard.take(m_fresh);
            m_fresh = false;
            fedAt = m_fedAt;
            fedCount = m_fedCount - m_fedBase;
            touchedCount = m_touchedCount - m_touchedBase;
            ownReads = m_ownReads;
            appTouches = m_split.appTouches();
        }

        bool took = false;
        bool cameUp = false;
        uint64_t answering = 0;
        Answer answer = Answer::None;
        std::string text;
        if (!closing.empty())
            close(keyboard, now, closing);
        int state = keyboard.state();
        if (state == kHidden && m_letGo) {
            m_letGo = false;
            line("keyboard: gone %.1f s after it closed", seconds(now - m_goingAt));
        }
        if (asking && state != kHidden) {
            if (!m_waiting) {
                m_waiting = true;
                m_waitingSince = now;
                // One let go gets its tries again for each ask that waits on it.
                if (m_letGo)
                    m_resends = 0;
            } else if (now - m_waitingSince >= kWaitForHidden) {
                line("keyboard: the last one still isn't gone after %.1f s, state %d, answered cancel", seconds(now - m_waitingSince), state);
                m_waiting = false;
                took = true;
                answering = asking;
                answer = Answer::Cancel;
            }
        } else if (asking) {
            m_waiting = false;
            took = true;
            if (textChanges.controls)
                line("keyboard: initial text had %u control characters, removed", textChanges.controls);
            if (textChanges.invalid)
                line("keyboard: initial text had %u invalid sequences, replaced", textChanges.invalid);
            if (textChanges.cut)
                line("keyboard: initial text had %u characters over the length %d, cut", textChanges.cut, request.maxLength);
            if (otherChanges.controls || otherChanges.invalid)
                line("keyboard: hint and OK label had %u control characters and %u invalid sequences, cleaned", otherChanges.controls, otherChanges.invalid);
            bool shown = bringUp(keyboard, request, state);
            if (!shown) {
                line("keyboard: closed failed, 0.0 s");
                answering = asking;
                answer = Answer::Cancel;
            } else {
                cameUp = true;
                m_up = true;
                m_going = false;
                m_upId = asking;
                m_upAt = m_lineAt = now;
                m_upRequest = request;
                m_upOriginal = original;
                m_live = request.live;
                m_liveText = request.text;
                m_liveAt = now;
                m_seen = state != kHidden;
                m_hiddenAt = -1;
                m_starved = false;
                m_ownCount = m_ownTouched = 0;
                m_appTouchBase = appTouches;
                fedCount = touchedCount = 0;
            }
        } else
            m_waiting = false;
        if (!m_up && !m_going && state != kHidden && !m_letGo) {
            m_going = true;
            m_goingAt = now;
            m_resends = 0;
            if (state == kFadeIn) {
                m_owed = true;
                line("keyboard: fading in with nothing up, sent away once it's up");
            } else {
                keyboard.disappear();
                m_owed = false;
                m_sentAt = now;
                line("keyboard: showing with nothing up, state %d, sent away", state);
            }
        }

        if (m_up) {
            int64_t last = std::max(fedAt, m_upAt);
            if (now - last >= kStarved) {
                if (!m_starved) {
                    m_starved = true;
                    m_starvedFrom = last;
                    line("keyboard: nothing fed for %.1f s%s", seconds(now - last), ownReads ? ", the frames read the GamePad" : "");
                }
                uint32_t own = 0;
                bool touched = false;
                if (ownReads && keyboard.read(own, touched)) {
                    ++m_ownCount;
                    if (touched)
                        ++m_ownTouched;
                } else
                    keyboard.lift();
            } else if (m_starved) {
                m_starved = false;
                line("keyboard: fed again after %.1f s", seconds(fedAt - m_starvedFrom));
            }
        }
        // One let go still runs while it shows, on a sample with nothing on it, since swkbd is
        // drawn for as long as it isn't hidden.
        if (m_letGo && !m_up && !m_going)
            keyboard.lift();
        if (m_up || m_going || m_letGo)
            keyboard.calc();
        if (m_up) {
            state = keyboard.state();
            if (state != kHidden) {
                m_seen = true;
                m_hiddenAt = -1;
            } else if (m_seen && m_hiddenAt < 0)
                m_hiddenAt = now;
            if (keyboard.decidedOk()) {
                text = keyboard.text();
                // Nothing changed: the field keeps what it had.
                if (m_sanitize && text == m_upRequest.text)
                    text = m_upOriginal;
                answering = m_upId;
                answer = Answer::Ok;
                close(keyboard, now, "ok");
            } else if (keyboard.decidedCancel()) {
                answering = m_upId;
                answer = Answer::Cancel;
                close(keyboard, now, "cancel");
            } else if (m_keys && !m_seen && now - m_upAt >= kShowWithin) {
                keyboard.disappear();
                m_keysRefused = true;
                line("keyboard: the keys alone never showed in %.1f s, the input form from now on", seconds(now - m_upAt));
                int formState = kHidden;
                if (bringUp(keyboard, m_upRequest, formState)) {
                    m_upAt = m_lineAt = now;
                    m_seen = formState != kHidden;
                } else {
                    answering = m_upId;
                    answer = Answer::Cancel;
                    close(keyboard, now, "failed");
                }
            } else if ((!m_seen && now - m_upAt >= kShowWithin) || (m_hiddenAt >= 0 && now - m_hiddenAt >= kShowWithin)) {
                answering = m_upId;
                answer = Answer::Cancel;
                close(keyboard, now, "hidden");
            } else if (now - m_lineAt >= 1000) {
                m_lineAt = now;
                char own[64] = "";
                if (m_ownCount)
                    snprintf(own, sizeof(own), ", %u read by the frames, %u with a touch", m_ownCount, m_ownTouched);
                char app[48] = "";
                if (appTouches != m_appTouchBase)
                    snprintf(app, sizeof(app), ", %u touches to the app", appTouches - m_appTouchBase);
                line("keyboard: up %.0f s, %llu samples fed, %llu with a touch, state %d%s%s", seconds(now - m_upAt),
                    static_cast<unsigned long long>(fedCount), static_cast<unsigned long long>(touchedCount), state, own, app);
            }
        } else if (m_going) {
            state = keyboard.state();
            if (state == kHidden) {
                m_going = false;
                m_owed = false;
            } else {
                sendAway(keyboard, now, state);
                if (now - m_goingAt >= kGoneWithin) {
                    line("keyboard: still going %.1f s after it closed, state %d, the GamePad goes back", seconds(now - m_goingAt), state);
                    m_going = false;
                    m_letGo = true;
                }
            }
        } else if (m_letGo) {
            state = keyboard.state();
            if (state != kHidden)
                sendAway(keyboard, now, state);
        }
        bool keysShowing = m_up && m_keys && m_seen;
        int keysTop = keysShowing ? std::max(m_upRequest.keysTop, 0) : 0;
        if (keysTop != m_keysTopShown) {
            if (keysTop)
                line("keyboard: touches that start above y=%d go to the app%s", keysTop, m_splitOn ? "" : ", but KEYBOARD_SPLIT is off");
            m_keysTopShown = keysTop;
        }
        if (!keysShowing)
            m_selected = false;
        else if (m_selected && keyboard.text() != m_selectedText) {
            m_selected = false;
            line("keyboard: the selection ended, the text changed");
        }
        if (pasting && keysShowing) {
            bool replace = m_selected;
            int put = keyboard.paste(pasted, replace);
            m_selected = false;
            line("keyboard: pasted %d units of %u characters%s", put, static_cast<unsigned>(characters(pasted)), replace ? " over the selection" : " at the end");
        } else if (pasting)
            line("keyboard: paste with no keys up, dropped");
        if (selecting && keysShowing) {
            int units = keyboard.selectAll();
            m_selected = units > 0;
            m_selectedText = keyboard.text();
            line("keyboard: %d units selected", units);
        } else if (selecting)
            line("keyboard: select with no keys up, dropped");
        bool typedNow = false;
        if (m_up && m_live && now - m_liveAt >= kLiveEvery) {
            m_liveAt = now;
            std::string typing = keyboard.text();
            if (typing != m_liveText) {
                m_liveText = std::move(typing);
                typedNow = true;
            }
        }

        std::lock_guard<std::mutex> locker(lock);
        if (took)
            m_taken = std::max(m_taken, asking);
        if (cameUp) {
            m_fedBase = m_fedCount;
            m_touchedBase = m_touchedCount;
        }
        // Only the newest ask gets an answer, and only while nothing has hidden it.
        if (answer != Answer::None && answering == m_asked && answering > m_dismissed) {
            m_answer = answer;
            m_answerText = std::move(text);
            m_typedFresh = false;
        } else if (typedNow && m_upId == m_asked && m_upId > m_dismissed) {
            m_typed = m_liveText;
            m_typedFresh = true;
        }
        m_shown = m_up || m_going;
        m_upShownId = m_up ? m_upId : 0;
        m_keysUp = keysShowing;
        m_keysSelected = m_selected;
        m_keysTop = keysTop;
        m_reserved = m_up || m_going ? m_upRequest.reservedButtons : 0;
    }

    // The log lines the frames made since the last take, oldest first. The frames' thread only.
    std::vector<std::string> takeLines() { return std::exchange(m_lines, { }); }

private:
    bool pending() const { return m_asked > m_taken && m_asked > m_dismissed; }

    // The keys alone for a keys-only ask until swkbd refuses them, the input form otherwise or
    // after a refusal. Whether swkbd took it, with its state after.
    template<typename Keyboard>
    bool bringUp(Keyboard& keyboard, const KeyboardAsk& request, int& state)
    {
        m_keys = request.keysOnly && !m_keysRefused;
        size_t units = SwkbdKeys::utf16Units(request.text);
        if (m_keys && !SwkbdKeys::fits(units)) {
            m_keys = false;
            line("keyboard: %u UTF-16 units of text is more than the keys alone hold, the input form this time",
                static_cast<unsigned>(units));
        }
        if (m_keys) {
            bool shown = keyboard.appearKeys(request);
            state = keyboard.state();
            line("keyboard: keys -> %s state %d", shown ? "true" : "false", state);
            if (shown)
                return true;
            m_keys = false;
            m_keysRefused = true;
            line("keyboard: the keys alone were refused, the input form from now on");
        }
        bool shown = keyboard.appear(request);
        state = keyboard.state();
        line("keyboard: appear -> %s state %d", shown ? "true" : "false", state);
        return shown;
    }

    // A Disappear during the fade-in panics swkbd or is dropped, so one closed then is sent away
    // once it's up.
    template<typename Keyboard>
    void close(Keyboard& keyboard, int64_t now, const std::string& why)
    {
        m_owed = keyboard.state() == kFadeIn;
        if (m_owed)
            line("keyboard: closed %s, %.1f s, still fading in, sent away once it's up", why.c_str(), seconds(now - m_upAt));
        else {
            keyboard.disappear();
            line("keyboard: closed %s, %.1f s", why.c_str(), seconds(now - m_upAt));
        }
        m_sentAt = now;
        m_resends = 0;
        m_up = false;
        m_starved = false;
        m_going = true;
        m_goingAt = now;
    }

    // For one going or let go that still shows: the Disappear it's owed once the fade-in ends, or
    // another when swkbd stays up past kResendEvery after the last, kResends at most.
    template<typename Keyboard>
    void sendAway(Keyboard& keyboard, int64_t now, int state)
    {
        if (m_owed) {
            if (state == kFadeIn)
                return;
            keyboard.disappear();
            m_owed = false;
            m_sentAt = now;
            line("keyboard: up now, state %d, sent away %.1f s after it closed", state, seconds(now - m_goingAt));
        } else if (state == kVisible && now - m_sentAt >= kResendEvery && m_resends < kResends) {
            keyboard.disappear();
            ++m_resends;
            m_sentAt = now;
            line("keyboard: still up %.1f s after it closed, sent away again (%d of %d)", seconds(now - m_goingAt), m_resends, kResends);
        }
    }

    static double seconds(int64_t milliseconds) { return milliseconds / 1000.0; }

    static size_t characters(const std::string& text)
    {
        return std::count_if(text.begin(), text.end(), [](char c) { return (static_cast<unsigned char>(c) & 0xc0) != 0x80; });
    }

    __attribute__((format(printf, 2, 3))) void line(const char* format, ...)
    {
        char buffer[256];
        va_list arguments;
        va_start(arguments, format);
        vsnprintf(buffer, sizeof(buffer), format, arguments);
        va_end(arguments);
        m_lines.push_back(buffer);
    }

    // What the other threads see, under the owner's lock. Asks count up from 1; an ask is dealt
    // with once m_taken reaches it and hidden once m_dismissed does.
    KeyboardAsk m_request;
    std::string m_requestOriginal;
    KeyboardTextChanges m_requestChanges;
    KeyboardTextChanges m_requestOther;
    bool m_sanitize { true };
    uint64_t m_asked { 0 };
    uint64_t m_taken { 0 };
    uint64_t m_dismissed { 0 };
    std::string m_dismissWhy;
    Answer m_answer { Answer::None };
    std::string m_answerText;
    bool m_fresh { false };
    int64_t m_fedAt { 0 };
    uint64_t m_fedCount { 0 };
    uint64_t m_touchedCount { 0 };
    uint64_t m_fedBase { 0 };
    uint64_t m_touchedBase { 0 };
    bool m_shown { false };
    // The ask the keyboard up is for as of the last frame, 0 when none is up.
    uint64_t m_upShownId { 0 };
    std::string m_typed;
    bool m_typedFresh { false };
    bool m_ownReads { false };
    std::string m_paste;
    bool m_pasteAsked { false };
    bool m_selectAllAsked { false };
    bool m_keysUp { false };
    bool m_keysSelected { false };
    // The keys' edge as of the last frame, 0 while they aren't showing or have none.
    int m_keysTop { 0 };
    bool m_splitOn { true };
    TouchSplit m_split;
    // The reserved buttons of the keyboard up or going, as of the last frame.
    uint32_t m_reserved { 0 };

    // The frames' own.
    bool m_up { false };
    uint64_t m_upId { 0 };
    int64_t m_upAt { 0 };
    KeyboardAsk m_upRequest;
    std::string m_upOriginal;
    // Whether what's up is the keys alone, and whether swkbd has refused them since the start.
    bool m_keys { false };
    bool m_keysRefused { false };
    // Whether all of the keys' text is selected, and what it was then.
    bool m_selected { false };
    std::string m_selectedText;
    // Whether swkbd has shown it since the Appear.
    bool m_seen { false };
    // When a keyboard that showed went hidden with no answer, -1 while it shows.
    int64_t m_hiddenAt { -1 };
    bool m_going { false };
    int64_t m_goingAt { 0 };
    // A Disappear owed to one closed during its fade-in, when the last was sent, and how many more
    // went after it.
    bool m_owed { false };
    int64_t m_sentAt { 0 };
    int m_resends { 0 };
    // A keyboard that wouldn't go, run on an empty sample until swkbd says it's hidden.
    bool m_letGo { false };
    bool m_waiting { false };
    int64_t m_waitingSince { 0 };
    int64_t m_lineAt { 0 };
    bool m_starved { false };
    int64_t m_starvedFrom { 0 };
    unsigned m_ownCount { 0 };
    unsigned m_ownTouched { 0 };
    // The split's app touches when the keyboard came up, and the edge last logged.
    uint32_t m_appTouchBase { 0 };
    int m_keysTopShown { 0 };
    // A live ask's text as last read, and when.
    bool m_live { false };
    std::string m_liveText;
    int64_t m_liveAt { 0 };
    std::vector<std::string> m_lines;
};

} // namespace Present
