/*
 * window.wiiu.cookies: the script that builds the object from the two native calls Bridge.cpp makes.
 * capabilities.cookies, from BridgeCapabilities.h, says whether a page has it. Plain C++, so the
 * Mac can test it.
 *
 *   wiiu.cookies.version          1
 *   wiiu.cookies.sealed           whether the app's cookie jar is sealed (WEBKIT_COOKIE_JAR_SEAL=1)
 *   wiiu.cookies.clearHost(host)  deletes the cookies, HttpOnly ones too, local storage and cache
 *                                 entries of host and its subdomains; returns how many cookies went,
 *                                 or -1 for a host that isn't a plain name
 *   wiiu.cookies.signInAllowed()  false while WEBKIT_CURL_VERBOSE sends every request to the log
 */

#pragma once

namespace Biscotti {

// The version of window.wiiu.cookies's shape, in capabilities.cookies.
constexpr int kCookiesVersion = 1;

// A function of (wiiu, clearHost, signInAllowed, sealed) that puts cookies on wiiu, frozen.
// clearHost takes a string and answers a number, signInAllowed answers a boolean. A host that isn't
// a string, or has a scheme, port or path, never reaches the engine. It runs before the page's
// scripts, so the builtins it keeps are the page's own untouched ones.
inline const char* cookiesScript()
{
    return R"JS((function (wiiu, clearHost, signInAllowed, sealed) {
    var plain = /^[A-Za-z0-9.-]+$/;
    var test = RegExp.prototype.test;
    var lower = String.prototype.toLowerCase;
    var cookies = {};
    Object.defineProperties(cookies, {
        version: { value: 1, enumerable: true },
        sealed: { value: !!sealed, enumerable: true },
        clearHost: {
            value: function clearHost_(host) {
                if (typeof host !== "string" || !test.call(plain, host))
                    return -1;
                return clearHost(lower.call(host));
            },
            enumerable: true
        },
        signInAllowed: {
            value: function signInAllowed_() { return !!signInAllowed(); },
            enumerable: true
        }
    });
    Object.freeze(cookies);
    Object.defineProperty(wiiu, "cookies", { value: cookies, enumerable: true });
}))JS";
}

} // namespace Biscotti
