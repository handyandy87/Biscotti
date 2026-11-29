/*
 * window.wiiu.trailer: a YouTube video resolved by the app into something the page's own <video>
 * plays, for a page with trailers. The script builds the object from the native call Bridge.cpp
 * makes. capabilities.trailer, from BridgeCapabilities.h, says whether a page has it. Plain C++, so
 * the Mac can test it.
 *
 *   wiiu.trailer.version         1
 *   wiiu.trailer.resolve(id)     asks the app for video id's streams. Answers a request number, or
 *                                0 for an id that isn't one (11 of A-Z, a-z, 0-9, - and _)
 *   wiiu.trailer.step(n, why)    the source request n gave didn't start: the app answers with the
 *                                next one down, or new urls for the same one when they're due.
 *                                false for a request that isn't the page's latest
 *   wiiu.trailer.cancel(n)       the page is done with request n
 *
 * Answers come as a "wiiutrailer" event on window, detail { request, type, ... }:
 *   type "play"   src (a URL for <video>), kind ("mp4" or "hls"), itag ("136+140", "18"), client,
 *                 title, length in seconds, steps
 *   type "error"  message, the words to show, and refused, true when the video won't play here at
 *                 all (age, sign-in, embedding, removed), so the page doesn't ask again
 *
 * The script hands the app JSON { op, request, videoId, why } with op "resolve", "step" or
 * "cancel", why cut to kTrailerWhyLimit characters, so the app's parser sees nothing else.
 */

#pragma once

#include <cstddef>
#include <string>

namespace Biscotti {

// The version of window.wiiu.trailer's shape, in capabilities.trailer and wiiu.trailer.version.
constexpr int kTrailerVersion = 1;

// The most characters of step()'s why that reach the app.
constexpr int kTrailerWhyLimit = 120;
// The most UTF-16 units of JSON the script hands the engine for one call, above a step() with every
// character of its why escaped. The engine drops a longer one.
constexpr size_t kTrailerJSONMost = 1024;

// A function of (wiiu, send, limit) that puts trailer on wiiu, read-only and frozen. send takes the
// JSON string. It runs before the page's scripts, so the builtins it keeps are the page's own
// untouched ones.
inline const char* trailerScript()
{
    return R"JS((function (wiiu, send, limit) {
    var idPattern = /^[A-Za-z0-9_-]{11}$/;
    var matches = Function.prototype.call.bind(RegExp.prototype.test);
    var stringify = JSON.stringify;
    var isArray = Array.isArray;
    var keys = Object.keys;
    // JSON for the records this script makes, written out here: JSON.stringify would call a
    // toJSON the page put on Object.prototype or Array.prototype. Strings and numbers go through
    // stringify, which looks up no toJSON for them.
    function json(value) {
        if (value === null || typeof value !== "object")
            return stringify(value);
        var out = "";
        if (isArray(value)) {
            for (var i = 0; i < value.length; i++)
                out += (i ? "," : "") + (value[i] === undefined ? "null" : json(value[i]));
            return "[" + out + "]";
        }
        var names = keys(value);
        for (var k = 0; k < names.length; k++) {
            if (value[names[k]] !== undefined)
                out += (out ? "," : "") + stringify(names[k]) + ":" + json(value[names[k]]);
        }
        return "{" + out + "}";
    }
    var last = 0;
    function whole(n) {
        return typeof n === "number" && n >= 1 && n <= last && Math.floor(n) === n;
    }
    var trailer = {};
    Object.defineProperties(trailer, {
        version: { value: 1, enumerable: true },
        resolve: {
            value: function resolve(id) {
                if (typeof id !== "string" || !matches(idPattern, id))
                    return 0;
                last += 1;
                send(json({ op: "resolve", request: last, videoId: id, why: "" }));
                return last;
            },
            enumerable: true
        },
        step: {
            value: function step(n, why) {
                if (!whole(n) || n !== last)
                    return false;
                send(json({ op: "step", request: n, videoId: "", why: typeof why === "string" ? why.slice(0, limit) : "" }));
                return true;
            },
            enumerable: true
        },
        cancel: {
            value: function cancel(n) {
                if (whole(n))
                    send(json({ op: "cancel", request: n, videoId: "", why: "" }));
            },
            enumerable: true
        }
    });
    Object.freeze(trailer);
    Object.defineProperty(wiiu, "trailer", { value: trailer, enumerable: true });
}))JS";
}

} // namespace Biscotti
