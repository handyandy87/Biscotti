/*
 * navigator.mediaSession and MediaMetadata for a build without WebKit's MEDIA_SESSION: the script
 * that builds them around one native call, and hands back the function the engine calls when the
 * player's previous, next or skip buttons ask for a page's handler. Plain C++, so the Mac can test
 * it.
 *
 *   navigator.mediaSession.setActionHandler(action, handler)   handler or null, as WebKit takes them
 *   navigator.mediaSession.metadata                            a MediaMetadata or null
 *   navigator.mediaSession.playbackState                       "none", "paused" or "playing"
 *   navigator.mediaSession.setPositionState(state)             checked, then kept for nothing
 *
 * Actions are WebKit's MediaSessionAction values. An unknown one throws a TypeError, as WebKit's
 * binding does.
 */

#pragma once

namespace Biscotti {

// A function of (navigator, window, report) that puts mediaSession on navigator and MediaMetadata
// on window, unless navigator has a mediaSession already, in which case it returns null. report
// gets the actions with a handler, comma separated in the order WebKit lists them, each time one is
// set or cleared. It returns run(action, amount), which calls the page's handler with a
// MediaSessionActionDetails, and says whether there was one. A number amount is seekTime for seekto
// and seekOffset for any other action.
// It runs before the page's scripts, so the builtins it keeps are the page's own untouched ones.
inline const char* mediaSessionScript()
{
    return R"JS((function (navigatorObject, windowObject, report) {
    if (navigatorObject.mediaSession)
        return null;
    var Err = TypeError;
    var defineProperty = Object.defineProperty;
    var slice = Array.prototype.slice;
    var actions = ["play", "pause", "seekbackward", "seekforward", "previoustrack", "nexttrack", "skipad", "stop", "seekto"];
    var handlers = Object.create(null);
    function known(action) {
        for (var i = 0; i < actions.length; ++i) {
            if (actions[i] === action)
                return true;
        }
        return false;
    }
    function names() {
        var out = [];
        for (var i = 0; i < actions.length; ++i) {
            if (handlers[actions[i]])
                out.push(actions[i]);
        }
        return out.join(",");
    }
    function text(value) { return value === undefined || value === null ? "" : String(value); }
    function MediaMetadata(init) {
        if (!(this instanceof MediaMetadata))
            throw new Err("Constructor MediaMetadata requires 'new'");
        init = init || {};
        this.title = text(init.title);
        this.artist = text(init.artist);
        this.album = text(init.album);
        this.artwork = init.artwork ? slice.call(init.artwork) : [];
    }
    var metadata = null;
    var state = "none";
    var session = {};
    Object.defineProperties(session, {
        metadata: {
            get: function () { return metadata; },
            set: function (value) {
                if (value !== null && value !== undefined && !(value instanceof MediaMetadata))
                    throw new Err("The provided value is not of type 'MediaMetadata'.");
                metadata = value === undefined ? null : value;
            },
            enumerable: true
        },
        playbackState: {
            get: function () { return state; },
            set: function (value) {
                if (value === "none" || value === "paused" || value === "playing")
                    state = value;
            },
            enumerable: true
        },
        setActionHandler: {
            value: function setActionHandler(action, handler) {
                if (arguments.length < 2)
                    throw new Err("Not enough arguments");
                action = String(action);
                if (!known(action))
                    throw new Err("The provided value '" + action + "' is not a valid enum value of type MediaSessionAction.");
                if (handler !== null && handler !== undefined && typeof handler !== "function")
                    throw new Err("Argument 2 ('handler') to MediaSession.setActionHandler must be a function");
                if (typeof handler === "function")
                    handlers[action] = handler;
                else
                    delete handlers[action];
                report(names());
            },
            enumerable: true
        },
        setPositionState: {
            value: function setPositionState(position) {
                if (!position)
                    return;
                if (position.duration === undefined && position.position === undefined && position.playbackRate === undefined)
                    return;
                var duration = Number(position.duration);
                var at = position.position === undefined ? 0 : Number(position.position);
                var rate = position.playbackRate === undefined ? 1 : Number(position.playbackRate);
                if (!(duration >= 0) || !isFinite(at) || !(at >= 0) || at > duration || !isFinite(rate) || !rate)
                    throw new Err("Invalid position state");
            },
            enumerable: true
        }
    });
    defineProperty(navigatorObject, "mediaSession", { value: session, enumerable: true, configurable: true });
    defineProperty(windowObject, "MediaMetadata", { value: MediaMetadata, writable: true, configurable: true });
    return function run(action, amount) {
        var handler = handlers[action];
        if (typeof handler !== "function")
            return false;
        var details = { action: action };
        if (typeof amount === "number") {
            if (action === "seekto")
                details.seekTime = amount;
            else
                details.seekOffset = amount;
        }
        handler.call(session, details);
        return true;
    };
}))JS";
}

} // namespace Biscotti
