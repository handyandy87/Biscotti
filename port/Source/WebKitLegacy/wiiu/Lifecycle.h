/*
 * What window.wiiu says about the app coming and going: foreground, the window event that follows
 * visibilitychange, and exit(). Plain C++, so the Mac can print the script and run it.
 *
 * The app marks the page hidden when ProcUI takes the foreground away for the HOME menu and visible
 * when it comes back (Tab::setVisible), which fires visibilitychange. The script turns that into
 * window.wiiu.foreground and a "wiiuforeground" event on window, with detail.foreground, for a page
 * that wants to ask the Wii U apart from a browser tab. exit() is the native function the app
 * answers, and is left off the object when the app doesn't.
 */

#pragma once

namespace Biscotti {

// A function of (wiiu, exit) that defines foreground, the event and, when exit isn't null, exit on
// wiiu, read-only. It runs before the page's scripts, so the builtins it keeps are the page's own
// untouched ones.
inline const char* lifecycleScript()
{
    return R"JS((function (wiiu, exit) {
    var target = window;
    var Custom = window.CustomEvent;
    var dispatch = window.dispatchEvent;
    var last = true;
    function hidden() { return !!(target.document && target.document.hidden); }
    function changed() {
        var now = !hidden();
        if (now === last)
            return;
        last = now;
        dispatch.call(target, new Custom("wiiuforeground", { detail: { foreground: now } }));
    }
    Object.defineProperty(wiiu, "foreground", {
        get: function () { return !hidden(); },
        enumerable: true
    });
    if (exit)
        Object.defineProperty(wiiu, "exit", { value: exit, enumerable: true });
    // The event goes to the document and bubbles to the window. Both are listened to in case the
    // document isn't there yet, and last keeps a change that arrives twice from counting twice.
    target.addEventListener("visibilitychange", changed);
    if (target.document && target.document.addEventListener)
        target.document.addEventListener("visibilitychange", changed);
}))JS";
}

} // namespace Biscotti
