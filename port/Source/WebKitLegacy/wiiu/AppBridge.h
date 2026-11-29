/*
 * window.wiiu.app: the app around the page, as a TV app framework gives it. The script builds the
 * object from the native calls Bridge.cpp makes. capabilities.app, from BridgeCapabilities.h, says
 * whether a page has it. Plain C++, so the Mac can test it.
 *
 *   wiiu.app.version     1
 *   wiiu.app.state       "running", or "suspended" while the HOME menu has the app
 *   wiiu.app.onsuspend   the page's function, called as the HOME menu takes the app
 *   wiiu.app.onresume    the page's function, called when the app comes back from it
 *   wiiu.app.exit()      asks the app to leave for the Wii U Menu, the same call as wiiu.exit();
 *                        left off when the app doesn't take it
 *   wiiu.app.address     the console's IPv4 address as dotted text, read each time, "" with no
 *                        link or with the address turned off
 *   wiiu.app.keys        { name: keyCode } for the media, color, info and channel keys the GamePad
 *                        and remotes can send, the codes webOS and Tizen TVs use, frozen
 *
 * suspend and resume follow visibilitychange, which the app fires with Tab::setVisible when ProcUI
 * releases and acquires the foreground, the same as wiiu.foreground. Each also goes to window as a
 * "wiiususpend" or "wiiuresume" event, after the handler. The engine thread takes the release from
 * a queue, so suspend can come while the HOME menu is already up, or with resume on the way back.
 */

#pragma once

#include <string>

namespace Biscotti {

// The version of window.wiiu.app's shape, in capabilities.app and wiiu.app.version.
constexpr int kAppVersion = 1;

struct AppKey {
    const char* name;
    int code;
};

// What wiiu.app.keys holds. The names are KeyboardEvent key values and the ones Tizen's
// tvinputdevice uses; the codes are the keyCode the page gets.
inline constexpr AppKey kAppKeys[] = {
    { "MediaPlayPause", 415 }, { "MediaRewind", 412 }, { "MediaFastForward", 417 },
    { "ColorF0Red", 403 }, { "ColorF1Green", 404 }, { "ColorF2Yellow", 405 }, { "ColorF3Blue", 406 },
    { "Info", 457 }, { "ChannelUp", 427 }, { "ChannelDown", 428 },
};

// kAppKeys as a JSON object.
inline std::string appKeysJSON()
{
    std::string out = "{";
    bool first = true;
    for (auto& key : kAppKeys) {
        if (!first)
            out += ',';
        first = false;
        out += '"';
        out += key.name;
        out += "\":";
        out += std::to_string(key.code);
    }
    out += '}';
    return out;
}

// A function of (wiiu, exit, address, keys JSON) that puts app on wiiu, read-only and sealed with
// only onsuspend and onresume writable. exit is the native function or null, address answers a
// string or is null. It runs before the page's scripts, so the builtins it keeps are the page's own
// untouched ones.
inline const char* appScript()
{
    return R"JS((function (wiiu, exit, address, keysJSON) {
    var target = window;
    var Custom = window.CustomEvent;
    var dispatch = window.dispatchEvent;
    function hidden() { return !!(target.document && target.document.hidden); }
    var suspended = hidden();
    var keys = JSON.parse(keysJSON);
    Object.freeze(keys);
    var app = {};
    var members = {
        version: { value: 1, enumerable: true },
        state: { get: function () { return suspended ? "suspended" : "running"; }, enumerable: true },
        address: {
            get: function () { return address ? String(address() || "") : ""; },
            enumerable: true
        },
        keys: { value: keys, enumerable: true },
        onsuspend: { value: null, writable: true, enumerable: true },
        onresume: { value: null, writable: true, enumerable: true }
    };
    if (exit)
        members.exit = { value: function exit_() { exit(); }, enumerable: true };
    Object.defineProperties(app, members);
    Object.seal(app);
    Object.defineProperty(wiiu, "app", { value: app, enumerable: true });
    function changed() {
        var now = hidden();
        if (now === suspended)
            return;
        suspended = now;
        var handler = now ? app.onsuspend : app.onresume;
        var threw = false;
        var error;
        if (typeof handler === "function") {
            try {
                handler.call(app);
            } catch (e) {
                threw = true;
                error = e;
            }
        }
        dispatch.call(target, new Custom(now ? "wiiususpend" : "wiiuresume"));
        if (threw)
            throw error;
    }
    // The event goes to the document and bubbles to the window. Both are listened to in case the
    // document isn't there yet, and suspended keeps a change that arrives twice from counting twice.
    target.addEventListener("visibilitychange", changed);
    if (target.document && target.document.addEventListener)
        target.document.addEventListener("visibilitychange", changed);
}))JS";
}

} // namespace Biscotti
