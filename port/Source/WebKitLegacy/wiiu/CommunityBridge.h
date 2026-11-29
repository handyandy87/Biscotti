/*
 * window.wiiu.community: the console's Miiverse post screen and portal for a page, the script that
 * builds the object from the three native calls Bridge.cpp makes and hands back the function the
 * engine calls when a call is answered. capabilities.community, from BridgeCapabilities.h, says
 * whether a page has it. Plain C++, so the Mac can test it.
 *
 *   wiiu.community.version   4
 *   wiiu.community.revival   "roseverse", "juxt" or "protaverse" once the engine has found which
 *                            Miiverse the console points at, "" until then and when there is none
 *   wiiu.community.name      the app's name for the community there, "" with no revival
 *   wiiu.community.pending   true from a post or open the engine took until its screen has the
 *                            foreground, the call is answered or 20 s pass, false otherwise. Read
 *                            from the engine at each get, so a reloaded page sees a call that's
 *                            still going. Each change goes to window as a "wiiucommunitypending"
 *                            CustomEvent with detail { pending }.
 *   wiiu.community.post(o)   o is { text, topic, searchKey, spoiler } plus any extras below. Opens the
 *                            system post screen with those filled in, and answers a Promise that
 *                            always resolves, never rejects, with { ok, result, reason, retryMs,
 *                            field, passed, unsupported }. result is "posted", "cancelled",
 *                            "refused" or "failed". reason is "" for posted and cancelled, the refusal
 *                            for refused ("text", "topic", "searchKey", "busy", "gap", "revival",
 *                            "community", "spoiler", "field", "unproven" or "unsupported") and
 *                            "library", "init", "screen" or "thread" for failed. A post screen that
 *                            came back without a result of 0 and a post id is failed with "screen",
 *                            and cancelled is a call the app's exit or a HOME release
 *                            stopped before the post screen was asked to open. retryMs is the wait
 *                            left on a "gap", 0 otherwise. field names the extra a "field",
 *                            "unproven" or "unsupported" refusal is about, "" otherwise. passed lists
 *                            the extras handed to the library and unsupported the ones it refused.
 *                            ok is true only for "posted".
 *   wiiu.community.open(o)   o is undefined or { communityId, postId, unproven }. Opens the Miiverse
 *                            portal on the community and answers the same way, with "opened" for
 *                            result where post has "posted". ok is true only for "opened".
 *
 * Extras, each optional: communityId (an integer from 1 to 4294967294, for post and open), appData
 * (bytes, up to 1024), externalUrl (printable ASCII, up to 255), externalImage (a JPEG up to
 * 512 KiB at 800x450, 400x240 or 320x240, or an 800x450 PNG up to 2 MiB as bytes or a "data:image/png;base64," URL, which the engine
 * turns into a JPEG) and postId (letters, digits, - and _, up to 22, for open only), thumbnail (a JPEG up to 128 KiB, 171x96, 171x103 or 171x128 to match the picture, 512 KiB with it; refused as "thumbnail" without externalImage), bodyMemo
 * (exactly 320x120x4 RGBA bytes, top-down, with text empty or left out; nonempty text beside it is refused as "bodyMemo"), stamps (an array of { side: 100 or 200, rgba } of side*side*4 RGBA bytes,
 * up to 100, 256 KiB of pixels in all), feeling (an integer from 0 to 5) and searchKeys (an array of 1 to 5
 * strings of 1 to 50 UTF-16 units, no NUL). Pixels are a Uint8Array, a Uint8ClampedArray or an ArrayBuffer. externalBinary and a
 * postId on a post are always refused as "field": the post screen takes the binary as an archive the
 * library builds, and a new post has no post id. Bytes are a Uint8Array or an ArrayBuffer. Every extra but communityId has no console
 * proof yet, so it's refused as "unproven" unless o.unproven has it set to true, for example
 * { appData: bytes, unproven: { appData: true } }. A name o has that isn't one of these is refused as
 * "field" with that name. The engine checks every extra again.
 *
 * The page never sees an id, a title id, an access key or a token, and the post screen is the one
 * place a post gets written and confirmed: nothing here posts by itself.
 */

#pragma once

namespace Biscotti {

// A function of (wiiu, info, post, open) that puts community on wiiu, frozen, and returns
// notify(request, json). info answers JSON text { revival, name, pending }, post takes text, topic, search key,
// spoiler and the extras' text and answers the request number, open takes the extras' text and does
// the same. The extras' text is one "name=value" line per extra, bytes as lowercase hex, and
// "unproven=" with a comma list of names. notify settles the Promise of that request with the
// engine's JSON { result, reason, retryMs, field, passed, unsupported }, the last two comma lists.
// Request 0 is a pending change instead, JSON { pending }, sent to window as the event. It runs before the page's scripts, so the builtins it keeps are the page's own untouched ones.
inline const char* communityScript()
{
    return R"JS((function (wiiu, info, post, open) {
    var P = Promise;
    var target = typeof window === "object" && window ? window : null;
    var Custom = target ? target.CustomEvent : null;
    var dispatch = target ? target.dispatchEvent : null;
    var matches = Function.prototype.call.bind(RegExp.prototype.test);
    // A surrogate with no partner, which the engine's conversion to UTF-8 would cut the string at.
    var lone = /[\ud800-\udbff](?![\udc00-\udfff])|(?:^|[^\ud800-\udbff])[\udc00-\udfff]/;
    var printable = /^[\x21-\x7e]+$/;
    var nul = /\0/;
    var postIdChars = /^[A-Za-z0-9_-]+$/;
    var parse = JSON.parse;
    var freeze = Object.freeze;
    var keys = Object.keys;
    var isInteger = Number.isInteger;
    var U8 = Uint8Array;
    var U8C = Uint8ClampedArray;
    var getBuffer = Function.prototype.call.bind(Object.getOwnPropertyDescriptor(Object.getPrototypeOf(U8.prototype), "buffer").get);
    var getOffset = Function.prototype.call.bind(Object.getOwnPropertyDescriptor(Object.getPrototypeOf(U8.prototype), "byteOffset").get);
    var getLength = Function.prototype.call.bind(Object.getOwnPropertyDescriptor(Object.getPrototypeOf(U8.prototype), "length").get);
    var isArray = Array.isArray;
    var AB = ArrayBuffer;
    var split = Function.prototype.call.bind(String.prototype.split);
    var charCode = Function.prototype.call.bind(String.prototype.charCodeAt);
    var slice = Function.prototype.call.bind(String.prototype.slice);
    var join = Function.prototype.call.bind(Array.prototype.join);
    var pending = Object.create(null);
    var hex = [];
    for (var h = 0; h < 256; h++)
        hex.push((h < 16 ? "0" : "") + h.toString(16));
    // Base64 digit values by character code, -1 for anything else.
    var digits = [];
    for (var d = 0; d < 128; d++)
        digits.push(-1);
    var alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (var a = 0; a < 64; a++)
        digits[charCode(alphabet, a)] = a;
    var pngUrl = "data:image/png;base64,";
    // name: [kind, cap, post, open, proven]. The engine has the same table. An image's cap is the
    // JPEG's; a PNG may be up to pngCap.
    var pngCap = 2097152;
    var extras = {
        communityId: ["id", 0, true, true, true],
        appData: ["bytes", 1024, true, false, false],
        externalUrl: ["url", 255, true, false, false],
        externalImage: ["image", 524288, true, false, false],
        externalBinary: ["bytes", 1024, false, false, false],
        postId: ["postId", 22, false, true, false],
        thumbnail: ["jpeg", 131072, true, false, false],
        bodyMemo: ["rgba", 153600, true, false, false],
        stamps: ["stamps", 262144, true, false, false],
        feeling: ["feeling", 5, true, false, false],
        searchKeys: ["keys", 50, true, false, false]
    };
    var own = Function.prototype.call.bind(Object.prototype.hasOwnProperty);
    var postNames = { text: 1, topic: 1, searchKey: 1, spoiler: 1, unproven: 1 };
    function answer(result, reason, retryMs, field, passed, unsupported) {
        return freeze({ ok: result === "posted" || result === "opened", result: result, reason: reason, retryMs: retryMs,
            field: field || "", passed: freeze(passed || []), unsupported: freeze(unsupported || []) });
    }
    function refused(reason, field) {
        return answer("refused", reason, 0, field);
    }
    function field(o, name) {
        var value = o[name];
        return value === undefined || value === null ? "" : value;
    }
    function list(text) {
        return typeof text === "string" && text ? split(text, ",") : [];
    }
    function readInfo() {
        var text = info();
        var parsed = typeof text === "string" ? parse(text) : null;
        return parsed && typeof parsed === "object" ? parsed : { revival: "", name: "" };
    }
    function bytesOf(value) {
        if (value instanceof AB)
            return new U8(value);
        return value instanceof U8 ? value : null;
    }
    // Pixel bytes from a Uint8Array, a Uint8ClampedArray or an ArrayBuffer, a view's own offset and
    // length honored. Null for anything else.
    function pixelsOf(value) {
        if (value instanceof AB)
            return new U8(value);
        if (value instanceof U8 || value instanceof U8C)
            return new U8(getBuffer(value), getOffset(value), getLength(value));
        return null;
    }
    // The lowercase hex of bytes, built in chunks so no array holds a string per byte.
    function hexOf(bytes) {
        var out = [];
        for (var from = 0; from < bytes.length; from += 4096) {
            var to = from + 4096 < bytes.length ? from + 4096 : bytes.length;
            var part = [];
            for (var k = from; k < to; k++)
                part.push(hex[bytes[k]]);
            out.push(join(part, ""));
        }
        return join(out, "");
    }
    // The UTF-8 of a string with no lone surrogate, as bytes.
    function utf8Of(text) {
        var out = [];
        for (var i = 0; i < text.length; i++) {
            var c = charCode(text, i);
            if (c >= 0xd800 && c < 0xdc00) {
                c = 0x10000 + ((c - 0xd800) << 10) + (charCode(text, ++i) - 0xdc00);
            }
            if (c < 0x80)
                out.push(c);
            else if (c < 0x800)
                out.push(0xc0 | (c >> 6), 0x80 | (c & 63));
            else if (c < 0x10000)
                out.push(0xe0 | (c >> 12), 0x80 | ((c >> 6) & 63), 0x80 | (c & 63));
            else
                out.push(0xf0 | (c >> 18), 0x80 | ((c >> 12) & 63), 0x80 | ((c >> 6) & 63), 0x80 | (c & 63));
        }
        return out;
    }
    // The bytes of a "data:image/png;base64," URL, null for any other string or bad base64.
    function pngUrlBytes(text) {
        if (typeof text !== "string" || slice(text, 0, pngUrl.length) !== pngUrl)
            return null;
        var end = text.length;
        var padding = 0;
        while (padding < 2 && end > pngUrl.length && charCode(text, end - 1) === 61) {
            end--;
            padding++;
        }
        var count = end - pngUrl.length;
        if ((count + padding) % 4 || count % 4 === 1 || count * 3 / 4 > pngCap + 3)
            return null;
        var bytes = new U8((count * 3) >> 2);
        var bits = 0, held = 0, out = 0;
        for (var i = pngUrl.length; i < end; i++) {
            var c = charCode(text, i);
            var v = c < 128 ? digits[c] : -1;
            if (v < 0)
                return null;
            bits = (bits << 6) | v;
            held += 6;
            if (held >= 8) {
                held -= 8;
                bytes[out++] = (bits >> held) & 255;
            }
        }
        return bytes;
    }
    function isJpeg(bytes) {
        return bytes[0] === 0xff && bytes[1] === 0xd8 && bytes[2] === 0xff;
    }
    function isPng(bytes) {
        return bytes.length >= 8 && bytes[0] === 0x89 && bytes[1] === 0x50 && bytes[2] === 0x4e && bytes[3] === 0x47
            && bytes[4] === 0x0d && bytes[5] === 0x0a && bytes[6] === 0x1a && bytes[7] === 0x0a;
    }
    // The extras' text for o, or { refusal, field } for the first extra the call can't take.
    function extrasText(o, call, others, scalarKey, bodyText) {
        var names = keys(o);
        var unproven = o.unproven;
        var flags = Object.create(null);
        if (unproven !== undefined && unproven !== null) {
            if (typeof unproven !== "object")
                return { refusal: "field", field: "unproven" };
            var flagNames = keys(unproven);
            for (var f = 0; f < flagNames.length; f++) {
                if (!own(extras, flagNames[f]) || typeof unproven[flagNames[f]] !== "boolean")
                    return { refusal: "field", field: flagNames[f] };
                if (unproven[flagNames[f]])
                    flags[flagNames[f]] = true;
            }
        }
        var lines = [];
        var on = [];
        for (var i = 0; i < names.length; i++) {
            var name = names[i];
            if (own(others, name))
                continue;
            if (!own(extras, name))
                return { refusal: "field", field: name };
            var spec = extras[name];
            var value = o[name];
            if (value === undefined)
                continue;
            if (!(call === "post" ? spec[2] : spec[3]))
                return { refusal: "field", field: name };
            var text;
            if (spec[0] === "id") {
                if (!isInteger(value) || value < 1 || value > 4294967294)
                    return { refusal: "field", field: name };
                text = String(value);
            } else if (spec[0] === "url" || spec[0] === "postId") {
                if (typeof value !== "string" || !value.length || value.length > spec[1] || !matches(spec[0] === "url" ? printable : postIdChars, value))
                    return { refusal: "field", field: name };
                text = value;
            } else if (spec[0] === "feeling") {
                if (!isInteger(value) || value < 0 || value > spec[1])
                    return { refusal: "field", field: name };
                text = String(value);
            } else if (spec[0] === "keys") {
                if (!isArray(value) || value.length < 1 || value.length > 5)
                    return { refusal: "field", field: name };
                var entries = [];
                for (var e = 0; e < value.length; e++) {
                    var key = own(value, e) ? value[e] : undefined;
                    if (typeof key !== "string" || !key.length || key.length > spec[1] || matches(lone, key) || matches(nul, key))
                        return { refusal: "field", field: name };
                    entries.push(hexOf(utf8Of(key)));
                }
                if (scalarKey)
                    return { refusal: "field", field: name };
                text = join(entries, ",");
            } else if (spec[0] === "stamps") {
                if (!isArray(value) || value.length < 1 || value.length > 100)
                    return { refusal: "field", field: name };
                var records = [];
                var budget = spec[1];
                for (var r = 0; r < value.length; r++) {
                    var stamp = own(value, r) ? value[r] : undefined;
                    if (!stamp || typeof stamp !== "object")
                        return { refusal: "field", field: name };
                    var side = stamp.side;
                    var pixels = pixelsOf(stamp.rgba);
                    if ((side !== 100 && side !== 200) || !pixels || pixels.length !== side * side * 4 || pixels.length > budget)
                        return { refusal: "field", field: name };
                    budget -= pixels.length;
                    records.push(side + ":" + hexOf(pixels));
                }
                text = join(records, ",");
            } else {
                var bytes;
                if (spec[0] === "rgba" || spec[0] === "jpeg")
                    bytes = pixelsOf(value);
                else
                    bytes = spec[0] === "image" && typeof value === "string" ? pngUrlBytes(value) : bytesOf(value);
                if (!bytes || !bytes.length)
                    return { refusal: "field", field: name };
                if (spec[0] === "image" ? typeof value === "string" ? !(isPng(bytes) && bytes.length <= pngCap)
                        : !(isJpeg(bytes) && bytes.length <= spec[1]) && !(isPng(bytes) && bytes.length <= pngCap)
                    : spec[0] === "rgba" ? bytes.length !== spec[1]
                    : spec[0] === "jpeg" ? !(isJpeg(bytes) && bytes.length <= spec[1])
                    : bytes.length > spec[1])
                    return { refusal: "field", field: name };
                if (spec[0] === "rgba" && bodyText)
                    return { refusal: "field", field: name };
                text = hexOf(bytes);
            }
            if (!spec[4] && !flags[name])
                return { refusal: "unproven", field: name };
            lines.push(name + "=" + text);
        }
        var flagged = keys(flags);
        for (var g = 0; g < flagged.length; g++)
            on.push(flagged[g]);
        if (on.length)
            lines.push("unproven=" + join(on, ","));
        return join(lines, "\n");
    }
    function settle(request, resolve) {
        // The engine has too many answers waiting already and dropped the call.
        if (request === -1) {
            resolve(refused("busy"));
            return;
        }
        if (typeof request !== "number" || !(request >= 1)) {
            resolve(answer("failed", "thread", 0));
            return;
        }
        pending[request] = resolve;
    }
    var community = {};
    Object.defineProperties(community, {
        version: { value: 4, enumerable: true },
        revival: { get: function () { return String(readInfo().revival); }, enumerable: true },
        name: { get: function () { return String(readInfo().name); }, enumerable: true },
        pending: { get: function () { return readInfo().pending === true; }, enumerable: true },
        post: {
            value: function post_(o) {
                return new P(function (resolve) {
                    if (!o || typeof o !== "object") {
                        resolve(refused("text"));
                        return;
                    }
                    var text, topic, searchKey, spoiler;
                    try {
                        text = field(o, "text");
                        topic = field(o, "topic");
                        searchKey = field(o, "searchKey");
                        spoiler = o.spoiler === true;
                    } catch (e) {
                        resolve(refused("text"));
                        return;
                    }
                    // Twice the engine's limits in UTF-16 units, so a long string never crosses
                    // to the engine; the engine counts the exact units.
                    if (typeof text !== "string" || text.length > 400 || matches(lone, text)) {
                        resolve(refused("text"));
                        return;
                    }
                    if (typeof topic !== "string" || topic.length > 100 || matches(lone, topic)) {
                        resolve(refused("topic"));
                        return;
                    }
                    if (typeof searchKey !== "string" || searchKey.length > 100 || matches(lone, searchKey)) {
                        resolve(refused("searchKey"));
                        return;
                    }
                    var more;
                    try {
                        more = extrasText(o, "post", postNames, searchKey, text);
                    } catch (e) {
                        resolve(refused("field", "extras"));
                        return;
                    }
                    if (typeof more !== "string") {
                        resolve(refused(more.refusal, more.field));
                        return;
                    }
                    settle(post(text, topic, searchKey, spoiler, more), resolve);
                });
            },
            enumerable: true
        },
        open: {
            value: function open_(o) {
                return new P(function (resolve) {
                    if (o !== undefined && o !== null && typeof o !== "object") {
                        resolve(refused("field", "options"));
                        return;
                    }
                    var more = "";
                    if (o) {
                        try {
                            more = extrasText(o, "open", { unproven: 1 });
                        } catch (e) {
                            resolve(refused("field", "extras"));
                            return;
                        }
                    }
                    if (typeof more !== "string") {
                        resolve(refused(more.refusal, more.field));
                        return;
                    }
                    settle(open(more), resolve);
                });
            },
            enumerable: true
        }
    });
    freeze(community);
    Object.defineProperty(wiiu, "community", { value: community, enumerable: true });
    return function notify(request, json) {
        if (request === 0) {
            if (dispatch)
                dispatch.call(target, new Custom("wiiucommunitypending", { detail: freeze({ pending: parse(json).pending === true }) }));
            return;
        }
        var resolve = pending[request];
        if (!resolve)
            return;
        delete pending[request];
        var body = parse(json);
        resolve(answer(String(body.result), String(body.reason), Number(body.retryMs) || 0,
            typeof body.field === "string" ? body.field : "", list(body.passed), list(body.unsupported)));
    };
}))JS";
}

} // namespace Biscotti
