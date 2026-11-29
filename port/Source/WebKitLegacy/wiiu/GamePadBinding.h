/*
 * window.wiiu.gamepad: the GamePad's buttons and sticks as a page sees them, and the page's say in
 * what the app does with them.
 */

#pragma once

#include "Biscotti.h"
#include <JavaScriptCore/JSBase.h>

namespace Biscotti {

class GamePadBinding {
public:
    explicit GamePadBinding(View::GamePad);
    ~GamePadBinding();

    // The main frame has a new window object: the last page's object stops answering, and the app
    // hears about the new page.
    void clear();
    // Makes the new window an object of its own, which object() hands back for window.wiiu.gamepad.
    // Empty when the script failed, with the reason in error.
    void install(JSGlobalContextRef, std::string& error);
    JSObjectRef object() const { return m_object; }

    void button(const char* name, uint32_t bit, bool down);
    void sticks(float leftX, float leftY, float rightX, float rightY);

    // For the page's calls.
    View::GamePad& handlers() { return m_handlers; }

private:
    void release();
    void dispatch(const char* type, const char* name);

    View::GamePad m_handlers;
    JSGlobalContextRef m_context { nullptr };
    JSObjectRef m_object { nullptr };
    JSObjectRef m_dispatch { nullptr };
    // setMapping and releaseKeys, whose private data release() clears so the page's calls find none.
    JSObjectRef m_calls[2] { };
    uint32_t m_pressed { 0 };
    float m_sticks[4] { };
    float m_sent[4] { };
};

} // namespace Biscotti
