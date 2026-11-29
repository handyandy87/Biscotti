/*
 * window.wiiu.idle: the script that builds the object from the three native calls Bridge.cpp makes,
 * and hands back the function the engine calls when the screensaver comes on or goes.
 * capabilities.idle, from BridgeCapabilities.h, says whether a page has it. Plain C++, so the Mac
 * can test it.
 *
 *   wiiu.idle.version         1
 *   wiiu.idle.state           "active" or "screensaver"
 *   wiiu.idle.keepAwake(on)   holds the screensaver off, or lets go; the app caps the hold
 *   wiiu.idle.setCard(card)   {title, artist, album, artUrl} for the screensaver's card, the text
 *                             cut to 256 characters and artUrl to 1024
 *   wiiu.idle.onchange        the page's function, called with the new state
 *
 * A change also goes to window as a "wiiuidle" event with detail.state, after onchange.
 */

#pragma once

namespace Biscotti {

// A function of (wiiu, getState, keepAwake, setCard) that puts idle on wiiu, read-only and sealed
// with only onchange writable, and returns notify(state). getState answers a string, keepAwake
// takes a boolean, setCard takes four strings. notify runs onchange and then dispatches the event,
// and throws what onchange threw once the event is out. It runs before the page's scripts, so the
// builtins it keeps are the page's own untouched ones.
inline const char* idleScript()
{
    return R"JS((function (wiiu, getState, keepAwake, setCard) {
    var target = window;
    var Custom = window.CustomEvent;
    var dispatch = window.dispatchEvent;
    function stateOf(value) { return value === "screensaver" ? "screensaver" : "active"; }
    function field(card, name, limit) {
        var value = card[name];
        return value === undefined || value === null ? "" : String(value).slice(0, limit);
    }
    var idle = {};
    Object.defineProperties(idle, {
        version: { value: 1, enumerable: true },
        state: { get: function () { return stateOf(getState()); }, enumerable: true },
        keepAwake: {
            value: function keepAwake_(on) { keepAwake(on === undefined ? true : !!on); },
            enumerable: true
        },
        setCard: {
            value: function setCard_(card) {
                if (!card || typeof card !== "object")
                    return;
                setCard(field(card, "title", 256), field(card, "artist", 256), field(card, "album", 256),
                    field(card, "artUrl", 1024));
            },
            enumerable: true
        },
        onchange: { value: null, writable: true, enumerable: true }
    });
    Object.seal(idle);
    Object.defineProperty(wiiu, "idle", { value: idle, enumerable: true });
    return function notify(state) {
        var now = stateOf(state);
        var handler = idle.onchange;
        var threw = false;
        var error;
        if (typeof handler === "function") {
            try {
                handler.call(idle, now);
            } catch (e) {
                threw = true;
                error = e;
            }
        }
        dispatch.call(target, new Custom("wiiuidle", { detail: { state: now } }));
        if (threw)
            throw error;
    };
}))JS";
}

} // namespace Biscotti
