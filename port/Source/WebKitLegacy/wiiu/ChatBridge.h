/*
 * window.wiiu.chat: an app's own chat screen on the GamePad, for a page with a live chat. The
 * script builds the object from the native calls Bridge.cpp makes. capabilities.chat, from
 * BridgeCapabilities.h, says whether a page has it. Plain C++, so the Mac can test it.
 *
 *   wiiu.chat.version    6
 *   wiiu.chat.start()    asks the app to turn the GamePad into its chat screen. true when it did,
 *                        false when it didn't (no GamePad), and the page goes on as it would
 *   wiiu.chat.update(o)  what the chat screen's top shows: { channel, login, game, title, tags,
 *                        viewers, uptime, live, avatar }, or null once the page leaves the channel
 *                        or the stream ends. avatar is the channel picture's https URL or empty.
 *                        title is the stream's title. uptime is whole seconds live, -1 when
 *                        unknown. avatar is version 4, title and uptime version 5.
 *   wiiu.chat.messages(a) chat messages for the screen, oldest first, as an array of
 *                        { id, login, display, color, badges, badgeUrls, text, emotes, first,
 *                        reply, deleted, action }. badgeUrls (version 5) are badge pictures,
 *                        https URLs on Twitch's picture CDN; one that doesn't fit is left out. emotes are { start, end, id } with code point
 *                        indexes into text, end included. deleted true with an id takes that
 *                        message away, with only a login all of that user's, with neither all.
 *                        Added in version 2.
 *   wiiu.chat.emotes(o)  an emote list for the emote grid: { list, emotes, reason }, list "global"
 *                        or "channel", emotes an array of { id, name, set, owner, type }. An
 *                        empty emotes with a reason says the list failed. Added in version 3.
 *   wiiu.chat.notice(s)  why Twitch refused the last message the page sent, for the screen to show
 *                        a few seconds above its Send bar. A string cut to kChatNoticeMost with
 *                        control characters made spaces; an empty one takes the notice away.
 *                        Added in version 6.
 *
 * The app sends a "wiiuchatcompose" event to window when it wants the page's chat box focused, so
 * the keyboard can come up for it. update() trims what it's given to kChatInfoLimits and hands the
 * app JSON with exactly those nine fields, so the app's parser never sees anything else. messages()
 * does the same with kChatMessageLimits, and passes at most kChatMessageLimits.batch a call.
 * emotes() trims to kChatEmoteLimits and drops a list name other than global or channel.
 */

#pragma once

#include <cstddef>
#include <string>

namespace Biscotti {

// The version of window.wiiu.chat's shape, in capabilities.chat and wiiu.chat.version.
constexpr int kChatVersion = 6;

// The most update() passes on: characters for channel, login, game, title and each tag, tags,
// characters for avatar, and the largest uptime in seconds (a larger one becomes -1).
struct ChatInfoLimits {
    int channel;
    int login;
    int game;
    int title;
    int tag;
    int tags;
    int avatar;
    int uptime;
};
inline constexpr ChatInfoLimits kChatInfoLimits { 64, 32, 128, 140, 32, 3, 256, 8640000 };

// The most messages() passes on: messages a call, characters for each field, badges, badge
// pictures and emotes a message, and characters for a badge picture's URL.
struct ChatMessageLimits {
    int batch;
    int id;
    int login;
    int display;
    int badge;
    int badges;
    int badgeUrls;
    int badgeUrl;
    int text;
    int emotes;
    int emote;
    int replyText;
};
inline constexpr ChatMessageLimits kChatMessageLimits { 30, 64, 25, 64, 24, 4, 6, 256, 500, 64, 64, 120 };

// The most emotes() passes on: emotes a call, characters for each string and the reason.
struct ChatEmoteLimits {
    int emotes;
    int id;
    int name;
    int set;
    int owner;
    int type;
    int reason;
};
inline constexpr ChatEmoteLimits kChatEmoteLimits { 1000, 64, 64, 64, 64, 16, 120 };

// The most notice() passes on, in characters.
constexpr int kChatNoticeMost = 160;

// The most UTF-16 units one of the script's calls hands the engine, above what kChatEmoteLimits
// and kChatMessageLimits allow with every character escaped. The engine drops a longer one.
constexpr size_t kChatJSONMost = 2 * 1024 * 1024;

// A function of (wiiu, start, update, messages, emotes, notice, limits JSON) that puts chat on wiiu, read-only and
// frozen. start answers a boolean, update takes a JSON string or null, messages a JSON array and emotes a JSON object. It runs before the page's scripts, so
// the builtins it keeps are the page's own untouched ones.
inline const char* chatScript()
{
    return R"JS((function (wiiu, start, update, messages, emotes, notice, limitsJSON) {
    var limits = JSON.parse(limitsJSON);
    var most = limits.messages;
    var emoteMost = limits.emotes;
    var colorPattern = /^#[0-9a-fA-F]{6}$/;
    var avatarPattern = /^https:\/\/[!#-~]+$/;
    var badgeUrlPattern = /^https:\/\/static-cdn\.jtvnw\.net\/[!#-\[\]-~]+$/;
    var matches = Function.prototype.call.bind(RegExp.prototype.test);
    var stringify = JSON.stringify;
    var isArray = Array.isArray;
    var keys = Object.keys;
    var floor = Math.floor;
    var finite = isFinite;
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
    function text(value, most) {
        return typeof value === "string" ? value.slice(0, most) : "";
    }
    function shape(info) {
        var tags = [];
        if (isArray(info.tags)) {
            for (var i = 0; i < info.tags.length && tags.length < limits.tags; i++) {
                if (typeof info.tags[i] === "string" && info.tags[i])
                    tags.push(info.tags[i].slice(0, limits.tag));
            }
        }
        var viewers = typeof info.viewers === "number" && finite(info.viewers) && info.viewers >= 0 ? floor(info.viewers) : -1;
        return {
            channel: text(info.channel, limits.channel),
            login: text(info.login, limits.login),
            game: text(info.game, limits.game),
            title: text(info.title, limits.title),
            tags: tags,
            viewers: viewers,
            uptime: whole(info.uptime, limits.uptime) ? info.uptime : -1,
            live: info.live === true,
            avatar: typeof info.avatar === "string" && info.avatar.length <= limits.avatar && matches(avatarPattern, info.avatar) ? info.avatar : ""
        };
    }
    function whole(value, top) {
        return typeof value === "number" && value >= 0 && value <= top && floor(value) === value;
    }
    function message(m) {
        var out = {
            id: text(m.id, most.id),
            login: text(m.login, most.login),
            display: text(m.display, most.display),
            color: typeof m.color === "string" && matches(colorPattern, m.color) ? m.color : "",
            badges: [],
            badgeUrls: [],
            text: text(m.text, most.text),
            emotes: [],
            first: m.first === true,
            reply: null,
            deleted: m.deleted === true,
            action: m.action === true
        };
        var i;
        if (isArray(m.badges)) {
            for (i = 0; i < m.badges.length && out.badges.length < most.badges; i++) {
                if (typeof m.badges[i] === "string" && m.badges[i])
                    out.badges.push(m.badges[i].slice(0, most.badge));
            }
        }
        if (isArray(m.badgeUrls)) {
            for (i = 0; i < m.badgeUrls.length && out.badgeUrls.length < most.badgeUrls; i++) {
                var u = m.badgeUrls[i];
                if (typeof u === "string" && u.length <= most.badgeUrl && matches(badgeUrlPattern, u))
                    out.badgeUrls.push(u);
            }
        }
        if (isArray(m.emotes)) {
            for (i = 0; i < m.emotes.length && out.emotes.length < most.emotes; i++) {
                var e = m.emotes[i];
                if (e && typeof e === "object" && whole(e.start, most.text) && whole(e.end, most.text) && e.start <= e.end && typeof e.id === "string" && e.id)
                    out.emotes.push({ start: e.start, end: e.end, id: e.id.slice(0, most.emote) });
            }
        }
        if (m.reply && typeof m.reply === "object")
            out.reply = { display: text(m.reply.display, most.display), text: text(m.reply.text, most.replyText) };
        return out;
    }
    function emoteList(o) {
        var out = [];
        for (var i = 0; isArray(o.emotes) && i < o.emotes.length && out.length < emoteMost.emotes; i++) {
            var e = o.emotes[i];
            if (e && typeof e === "object" && typeof e.id === "string" && e.id && typeof e.name === "string" && e.name) {
                out.push({
                    id: text(e.id, emoteMost.id),
                    name: text(e.name, emoteMost.name),
                    set: text(e.set, emoteMost.set),
                    owner: text(e.owner, emoteMost.owner),
                    type: text(e.type, emoteMost.type)
                });
            }
        }
        return out;
    }
    var chat = {};
    Object.defineProperties(chat, {
        version: { value: 6, enumerable: true },
        start: { value: function start_() { return start() === true; }, enumerable: true },
        update: {
            value: function update_(info) {
                update(info && typeof info === "object" ? json(shape(info)) : null);
            },
            enumerable: true
        },
        messages: {
            value: function messages_(list) {
                if (!isArray(list))
                    return;
                var out = [];
                for (var i = 0; i < list.length && out.length < most.batch; i++) {
                    if (list[i] && typeof list[i] === "object")
                        out.push(message(list[i]));
                }
                if (out.length)
                    messages(json(out));
            },
            enumerable: true
        },
        emotes: {
            value: function emotes_(o) {
                if (!o || typeof o !== "object" || (o.list !== "global" && o.list !== "channel"))
                    return;
                emotes(json({ list: o.list, emotes: emoteList(o), reason: text(o.reason, emoteMost.reason) }));
            },
            enumerable: true
        },
        notice: {
            value: function notice_(s) {
                if (typeof s !== "string")
                    return;
                notice(s.slice(0, limits.notice).replace(/[\u0000-\u001f\u007f]/g, " "));
            },
            enumerable: true
        }
    });
    Object.freeze(chat);
    Object.defineProperty(wiiu, "chat", { value: chat, enumerable: true });
}))JS";
}

// kChatInfoLimits as the JSON object the script takes, with kChatMessageLimits in it as messages and kChatEmoteLimits as emotes.
inline std::string chatLimitsJSON()
{
    auto& limits = kChatInfoLimits;
    auto& most = kChatMessageLimits;
    auto& emotes = kChatEmoteLimits;
    auto field = [](const char* name, int value) { return std::string(",\"") + name + "\":" + std::to_string(value); };
    return "{\"channel\":" + std::to_string(limits.channel) + field("login", limits.login) + field("game", limits.game)
        + field("title", limits.title) + field("tag", limits.tag) + field("tags", limits.tags) + field("avatar", limits.avatar) + field("uptime", limits.uptime) + ",\"messages\":{\"batch\":" + std::to_string(most.batch)
        + field("id", most.id) + field("login", most.login) + field("display", most.display) + field("badge", most.badge)
        + field("badges", most.badges) + field("badgeUrls", most.badgeUrls) + field("badgeUrl", most.badgeUrl) + field("text", most.text) + field("emotes", most.emotes) + field("emote", most.emote)
        + field("replyText", most.replyText) + "},\"emotes\":{\"emotes\":" + std::to_string(emotes.emotes) + field("id", emotes.id)
        + field("name", emotes.name) + field("set", emotes.set) + field("owner", emotes.owner) + field("type", emotes.type)
        + field("reason", emotes.reason) + "},\"notice\":" + std::to_string(kChatNoticeMost) + "}";
}

} // namespace Biscotti
