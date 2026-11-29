/*
 * window.wiiu.input: the script that builds the object from the two native calls Bridge.cpp makes,
 * and the JSON the remotes list goes over as. capabilities.input, from BridgeCapabilities.h, says
 * whether a page has it. Plain C++, so the Mac can test it.
 *
 *   wiiu.input.remotes()            the remotes connected now: channel, kind, battery 0 to 4 or
 *                                   null, charging, rumble, speaker, frozen
 *   wiiu.input.rumble(options)      {channel, pattern} or {channel, on, off, count}, true when the
 *                                   motor took it
 *   wiiu.input.patterns             the patterns rumble() knows, frozen
 *
 * channel is 0 to 3, or left out for the remote holding the pointer. on and off are milliseconds,
 * count is how many pulses.
 */

#pragma once

#include "BridgeCapabilities.h"

#include <string>
#include <vector>

namespace Biscotti {

inline std::string remotesJSON(const std::vector<RemoteInfo>& remotes)
{
    std::string out = "[";
    for (size_t i = 0; i < remotes.size(); ++i) {
        const RemoteInfo& remote = remotes[i];
        if (i)
            out += ',';
        out += "{\"channel\":" + std::to_string(remote.channel) + ",\"kind\":";
        appendJSONString(out, remote.kind);
        out += ",\"battery\":";
        out += remote.battery >= 0 ? std::to_string(remote.battery) : std::string("null");
        out += ",\"charging\":";
        out += remote.charging ? "true" : "false";
        out += ",\"rumble\":";
        out += remote.rumble ? "true" : "false";
        out += ",\"speaker\":";
        out += remote.speaker ? "true" : "false";
        out += '}';
    }
    out += ']';
    return out;
}

// A function of (wiiu, remotes, rumble, patterns JSON) that puts input on wiiu, read-only and
// frozen. remotes takes nothing and answers the JSON above; rumble takes (channel, pattern, on, off,
// count) with channel -1 for the pointer's owner and pattern "" for on, off and count, and answers a
// boolean.
inline const char* inputScript()
{
    return R"JS((function (wiiu, remotes, rumble, json) {
    var patterns = Object.freeze(JSON.parse(json));
    function count(value, fallback) {
        var number = Math.floor(Number(value));
        return isFinite(number) && number >= 0 ? Math.min(number, 2147483647) : fallback;
    }
    var input = {
        patterns: patterns,
        remotes: function remotes_() {
            var list = JSON.parse(String(remotes()));
            for (var i = 0; i < list.length; i++)
                Object.freeze(list[i]);
            return Object.freeze(list);
        },
        rumble: function rumble_(options) {
            options = options && typeof options == "object" ? options : {};
            var channel = options.channel === undefined ? -1 : count(options.channel, 99);
            if (options.pattern !== undefined)
                return rumble(channel, String(options.pattern), 0, 0, 0) === true;
            return rumble(channel, "", count(options.on, 0), count(options.off, 0), count(options.count, 1)) === true;
        }
    };
    Object.freeze(input);
    Object.defineProperty(wiiu, "input", { value: input, enumerable: true });
}))JS";
}

} // namespace Biscotti
