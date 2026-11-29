/*
 * window.wiiu.sound: the script that builds the object from the two native calls Bridge.cpp makes.
 * capabilities.sound, from BridgeCapabilities.h, says whether a page has it. Plain C++, so the Mac
 * can test it.
 *
 *   wiiu.sound.names        the sounds play() knows, frozen
 *   wiiu.sound.play(name)   plays one, true when it started
 *   wiiu.sound.play(name, {target, channel})
 *                           target "tv", "remote" or "both", channel 0 to 3 or left out for the
 *                           remote holding the pointer
 *   wiiu.sound.speakers()   the channels whose remote speaker is on now, frozen
 *   wiiu.sound.mute(on)     stops the app's UI sounds for this page, or lets them play again
 *
 * The mute lasts until the page goes: the next page starts unmuted.
 */

#pragma once

#include "BridgeCapabilities.h"

namespace Biscotti {

// A function of (wiiu, play, mute, names JSON, speakers) that puts sound on wiiu, read-only and
// frozen. play takes (name, target, channel) with target "" for the app's own choice and answers a
// boolean, mute takes a boolean, speakers answers a bit per channel.
inline const char* soundScript()
{
    return R"JS((function (wiiu, play, mute, json, speakers) {
    var names = Object.freeze(JSON.parse(json));
    var sound = {
        names: names,
        play: function play_(name, options) {
            if (!options || typeof options != "object")
                return play(String(name), "", -1) === true;
            var target = options.target === undefined ? "tv" : String(options.target);
            var channel = options.channel === undefined ? -1 : Math.floor(Number(options.channel));
            return play(String(name), target, isFinite(channel) && channel >= 0 ? Math.min(channel, 99) : -1) === true;
        },
        mute: function mute_(on) { mute(on === undefined ? true : !!on); },
        speakers: function speakers_() {
            var bits = typeof speakers == "function" ? Number(speakers()) : 0;
            var list = [];
            for (var channel = 0; channel < 4; channel++) {
                if (bits & (1 << channel))
                    list.push(channel);
            }
            return Object.freeze(list);
        }
    };
    Object.freeze(sound);
    Object.defineProperty(wiiu, "sound", { value: sound, enumerable: true });
}))JS";
}

} // namespace Biscotti
