/*
 * What window.wiiu.capabilities says, as the JSON the page's object gets built from, and the script
 * that puts it, the version and has() on window.wiiu. Plain C++, so the Mac can test it.
 *
 * player is false on a page without window.wiiu.player, discovery on one without
 * window.wiiu.discovery, playbackRate on one whose <video> and <audio> play every rate at 1,
 * connect on one without window.wiiu.connect, videoplayer on one without
 * window.wiiu.videoplayer, app on one without window.wiiu.app, cookies on one without
 * window.wiiu.cookies, chat on one without window.wiiu.chat, wake on one without
 * window.wiiu.wake, trailer on one without window.wiiu.trailer, community on one without
 * window.wiiu.community, and gamepad and storage are
 * false when nothing in them is, so has() on one of them says whether the page has any of it.
 */

#pragma once

#include "AppBridge.h"
#include "BridgeVersion.h"
#include "ChatBridge.h"
#include "TrailerBridge.h"
#include "CookieBridge.h"
#include "ConnectModel.h"
#include "Biscotti.h"
#include "Discovery.h"
#include "VideoMode.h"
#include "Community.h"
#include "Wake.h"

#include <cstdio>
#include <string>
#include <vector>

namespace Biscotti {

struct Capabilities {
    // The page has window.wiiu.player, which can do playerFeatures.
    bool player { false };
    Player::Features playerFeatures;
    // The app brings up a keyboard when a text field takes focus.
    bool keyboard { false };
    View::Input input;
    bool cookies { false };
    bool localStorage { false };
    bool indexedDB { false };
    // Cookies and web storage are kept across starts: the cookie jar is a file in the data folder,
    // not the memory it falls back to.
    bool persistentStorage { false };
    // Hosts the app sends to an address of its own.
    std::vector<std::string> mappedHosts;
    bool video { false };
    // The playbackRates a <video> or <audio> plays, slowest to fastest. Both 0 when every rate plays
    // at 1. A media's own cap can be lower, and the element then reads the lowered rate back.
    double slowestRate { 0 };
    double fastestRate { 0 };
    bool mediaSource { false };
    // The app's FFmpeg set has the Matroska demuxer, so .mkv files play directly.
    bool matroska { false };
    bool webAudio { false };
    // The page draws on the GPU, CSS animations and transitions included.
    bool compositing { false };
    // The page has window.wiiu.exit(), which asks the app to leave for the Wii U Menu.
    bool exit { false };
    // The page has window.wiiu.discovery, which can probe these ports. Empty when it hasn't.
    std::vector<uint16_t> discoveryPorts;
    // The page has window.wiiu.connect, the app's Connect player.
    bool connect { false };
    // The page has window.wiiu.gamepad, with the buttons' and sticks' state and events.
    bool gamePadObject { false };
    // The page has window.wiiu.videoplayer, the full-screen player's viewMode and end().
    bool videoplayer { false };
    // The page has window.wiiu.sound, which plays these of the app's UI sounds. Empty when it hasn't.
    std::vector<std::string> soundNames;
    // The page has window.wiiu.input, which lists the remotes and rumbles them with these patterns
    // or its own pulses.
    bool remotes { false };
    std::vector<std::string> rumblePatterns;
    // A remote that can rumble, and one with a speaker, was connected as the page loaded.
    bool rumble { false };
    bool speaker { false };
    // The page has window.wiiu.idle, the app's screensaver.
    bool idle { false };
    // The page has window.wiiu.app, and its address reads the console's own.
    bool app { false };
    bool appAddress { false };
    // The page has window.wiiu.cookies, and whether the app's cookie jar is sealed.
    bool cookieControl { false };
    bool cookiesSealed { false };
    // The page has window.wiiu.chat, the app's own chat screen on the GamePad.
    bool chat { false };
    // The page has window.wiiu.wake, which sends Wake-on-LAN magic packets to the console's subnet.
    bool wake { false };
    // The page has window.wiiu.trailer, YouTube trailers the app resolves.
    bool trailer { false };
    // The page has window.wiiu.community, the console's Miiverse post screen for the app.
    bool community { false };
};

// The version of window.wiiu.sound's shape, in capabilities.sound.
constexpr int kSoundVersion = 2;

// The version of window.wiiu.input's shape, in capabilities.input.
constexpr int kInputVersion = 1;

// The version of window.wiiu.idle's shape, in capabilities.idle.
constexpr int kIdleVersion = 1;

inline std::string bridgeVersionString()
{
    return std::to_string(kBridgeMajor) + "." + std::to_string(kBridgeMinor) + "." + std::to_string(kBridgePatch);
}

inline void appendJSONString(std::string& out, const std::string& value)
{
    out += '"';
    for (unsigned char c : value) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += static_cast<char>(c);
        } else if (c < 0x20) {
            char escaped[8];
            snprintf(escaped, sizeof(escaped), "\\u%04x", c);
            out += escaped;
        } else
            out += static_cast<char>(c);
    }
    out += '"';
}

inline std::string capabilitiesJSON(const Capabilities& capabilities)
{
    std::string out;
    auto flag = [&](const char* name, bool value, bool first = false) {
        if (!first)
            out += ',';
        appendJSONString(out, name);
        out += value ? ":true" : ":false";
    };

    out += "{\"player\":";
    auto& features = capabilities.playerFeatures;
    if (capabilities.player) {
        out += '{';
        flag("live", features.live, true);
        flag("vod", features.vod);
        flag("seek", features.seek);
        flag("quality", features.quality);
        flag("ads", features.ads);
        flag("captions", features.captions);
        out += '}';
    } else
        out += "false";

    flag("keyboard", capabilities.keyboard);

    out += ",\"gamepad\":";
    if (capabilities.input.touch || capabilities.input.buttons || capabilities.input.sticks || capabilities.gamePadObject) {
        out += '{';
        flag("touch", capabilities.input.touch, true);
        flag("buttons", capabilities.input.buttons);
        flag("sticks", capabilities.input.sticks);
        flag("events", capabilities.gamePadObject);
        out += '}';
    } else
        out += "false";

    out += ",\"storage\":";
    if (capabilities.cookies || capabilities.localStorage || capabilities.indexedDB) {
        out += '{';
        flag("cookies", capabilities.cookies, true);
        flag("localStorage", capabilities.localStorage);
        flag("indexedDB", capabilities.indexedDB);
        flag("persistent", capabilities.persistentStorage);
        out += '}';
    } else
        out += "false";

    out += ",\"mappedHosts\":[";
    for (size_t i = 0; i < capabilities.mappedHosts.size(); ++i) {
        if (i)
            out += ',';
        appendJSONString(out, capabilities.mappedHosts[i]);
    }
    out += ']';

    flag("video", capabilities.video);

    out += ",\"playbackRate\":";
    if (capabilities.video && capabilities.slowestRate > 0 && capabilities.fastestRate > capabilities.slowestRate) {
        char range[64];
        snprintf(range, sizeof(range), "{\"min\":%g,\"max\":%g}", capabilities.slowestRate, capabilities.fastestRate);
        out += range;
    } else
        out += "false";

    flag("mediaSource", capabilities.mediaSource);
    flag("matroska", capabilities.matroska);
    flag("webAudio", capabilities.webAudio);
    flag("compositing", capabilities.compositing);
    flag("exit", capabilities.exit);

    out += ",\"discovery\":";
    if (!capabilities.discoveryPorts.empty()) {
        out += "{\"version\":" + std::to_string(Discovery::kVersion) + ",\"protocols\":[\"udp\",\"udp-json\"],\"ports\":[";
        for (size_t i = 0; i < capabilities.discoveryPorts.size(); ++i) {
            if (i)
                out += ',';
            out += std::to_string(capabilities.discoveryPorts[i]);
        }
        out += "]}";
    } else
        out += "false";

    out += ",\"connect\":";
    out += capabilities.connect ? Connect::capabilityJSON() : "false";

    out += ",\"sound\":";
    if (!capabilities.soundNames.empty()) {
        out += "{\"version\":" + std::to_string(kSoundVersion) + ",\"names\":[";
        for (size_t i = 0; i < capabilities.soundNames.size(); ++i) {
            if (i)
                out += ',';
            appendJSONString(out, capabilities.soundNames[i]);
        }
        out += "]}";
    } else
        out += "false";

    out += ",\"input\":";
    if (capabilities.remotes) {
        out += "{\"version\":" + std::to_string(kInputVersion) + ",\"rumble\":";
        out += capabilities.rumble ? "true" : "false";
        out += ",\"speaker\":";
        out += capabilities.speaker ? "true" : "false";
        out += ",\"patterns\":[";
        for (size_t i = 0; i < capabilities.rumblePatterns.size(); ++i) {
            if (i)
                out += ',';
            appendJSONString(out, capabilities.rumblePatterns[i]);
        }
        out += "]}";
    } else
        out += "false";
    out += ",\"idle\":";
    out += capabilities.idle ? "{\"version\":" + std::to_string(kIdleVersion) + "}" : std::string("false");
    out += ",\"app\":";
    if (capabilities.app) {
        out += "{\"version\":" + std::to_string(kAppVersion);
        flag("exit", capabilities.exit);
        flag("address", capabilities.appAddress);
        flag("keys", true);
        out += '}';
    } else
        out += "false";
    out += ",\"chat\":";
    out += capabilities.chat ? "{\"version\":" + std::to_string(kChatVersion) + "}" : std::string("false");
    out += ",\"videoplayer\":";
    out += capabilities.videoplayer ? "{\"version\":" + std::to_string(VideoMode::kVersion) + "}" : "false";
    out += ",\"cookies\":";
    if (capabilities.cookieControl) {
        out += "{\"version\":" + std::to_string(kCookiesVersion);
        flag("sealed", capabilities.cookiesSealed);
        out += '}';
    } else
        out += "false";
    out += ",\"wake\":";
    out += capabilities.wake ? "{\"version\":" + std::to_string(Wake::kVersion) + "}" : std::string("false");
    out += ",\"trailer\":";
    out += capabilities.trailer ? "{\"version\":" + std::to_string(kTrailerVersion) + "}" : std::string("false");
    out += ",\"community\":";
    out += capabilities.community ? "{\"version\":" + std::to_string(Community::kVersion) + "}" : std::string("false");
    out += '}';
    return out;
}

// A function of (wiiu, major, minor, patch, capabilities JSON) that defines version, capabilities
// and has() on wiiu, read-only and frozen. It runs before any of the page's scripts, so the
// builtins it calls are the page's own untouched ones. has() calls String, split, Array.isArray
// and hasOwnProperty each time, so a page that replaces those changes its own answers.
inline const char* bridgeScript()
{
    return R"JS((function (wiiu, major, minor, patch, json) {
    function freeze(value) {
        if (value && typeof value == "object") {
            Object.keys(value).forEach(function (key) { freeze(value[key]); });
            Object.freeze(value);
        }
        return value;
    }
    var capabilities = freeze(JSON.parse(json));
    var version = { major: major, minor: minor, patch: patch };
    Object.defineProperty(version, "toString", {
        value: function toString() { return major + "." + minor + "." + patch; }
    });
    Object.freeze(version);
    function has(name) {
        var value = capabilities;
        var parts = String(name).split(".");
        for (var i = 0; i < parts.length; i++) {
            if (!value || typeof value != "object" || Array.isArray(value)
                || !Object.prototype.hasOwnProperty.call(value, parts[i]))
                return false;
            value = value[parts[i]];
        }
        return Array.isArray(value) ? value.length > 0 : !!value;
    }
    Object.defineProperty(wiiu, "version", { value: version, enumerable: true });
    Object.defineProperty(wiiu, "capabilities", { value: capabilities, enumerable: true });
    Object.defineProperty(wiiu, "has", { value: has, enumerable: true });
}))JS";
}

} // namespace Biscotti
