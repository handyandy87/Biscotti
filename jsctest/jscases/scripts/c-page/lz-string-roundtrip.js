var hot = 20;

function rng(seed) {
    var s = seed >>> 0;
    return function () {
        s = (s + 0x6D2B79F5) >>> 0;
        var t = s;
        t = Math.imul(t ^ (t >>> 15), t | 1);
        t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
        return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
    };
}

var B64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=";

function compress(input, bpc, charOf) {
    var dict = new Map(), toCreate = new Set();
    var w = "", enlargeIn = 2, dictSize = 3, numBits = 2;
    var out = [], val = 0, pos = 0;
    function bit(b) {
        val = (val << 1) | b;
        if (pos === bpc - 1) {
            out.push(charOf(val));
            val = 0;
            pos = 0;
        } else
            pos++;
    }
    function bits(value, n) {
        for (var i = 0; i < n; i++) {
            bit(value & 1);
            value >>= 1;
        }
    }
    function tick() {
        enlargeIn--;
        if (enlargeIn === 0) {
            enlargeIn = 1 << numBits;
            numBits++;
        }
    }
    function emit(token) {
        if (toCreate.has(token)) {
            var code = token.charCodeAt(0);
            if (code < 256) {
                bits(0, numBits);
                bits(code, 8);
            } else {
                bits(1, numBits);
                bits(code, 16);
            }
            tick();
            toCreate["delete"](token);
        } else
            bits(dict.get(token), numBits);
        tick();
    }
    for (var i = 0; i < input.length; i++) {
        var c = input.charAt(i);
        if (!dict.has(c)) {
            dict.set(c, dictSize++);
            toCreate.add(c);
        }
        var wc = w + c;
        if (dict.has(wc))
            w = wc;
        else {
            emit(w);
            dict.set(wc, dictSize++);
            w = c;
        }
    }
    if (w !== "")
        emit(w);
    bits(2, numBits);
    while (pos !== 0)
        bit(0);
    return out.join("");
}

function decompress(data, bpc, valueOf) {
    var idx = 0, cur = 0, left = 0;
    function bit() {
        if (left === 0) {
            if (idx > data.length + 1)
                throw new Error("eof");
            cur = idx < data.length ? valueOf(data.charAt(idx)) : 0;
            idx++;
            left = bpc;
        }
        left--;
        return (cur >> left) & 1;
    }
    function bits(n) {
        var v = 0;
        for (var i = 0; i < n; i++)
            v |= bit() << i;
        return v;
    }
    var dict = [0, 1, 2];
    var enlargeIn = 4, dictSize = 4, numBits = 3;
    var first = bits(2);
    if (first === 2)
        return "";
    var c = String.fromCharCode(bits(first === 0 ? 8 : 16));
    dict[3] = c;
    var w = c;
    var result = [c];
    for (;;) {
        var code = bits(numBits);
        if (code === 0 || code === 1) {
            dict[dictSize++] = String.fromCharCode(bits(code === 0 ? 8 : 16));
            code = dictSize - 1;
            enlargeIn--;
        } else if (code === 2)
            return result.join("");
        if (enlargeIn === 0) {
            enlargeIn = 1 << numBits;
            numBits++;
        }
        var entry;
        if (dict[code] !== undefined)
            entry = dict[code];
        else if (code === dictSize)
            entry = w + w.charAt(0);
        else
            return null;
        result.push(entry);
        dict[dictSize++] = w + entry.charAt(0);
        enlargeIn--;
        w = entry;
        if (enlargeIn === 0) {
            enlargeIn = 1 << numBits;
            numBits++;
        }
    }
}

function toBase64(s) {
    var out = compress(s, 6, function (v) { return B64.charAt(v); });
    while (out.length % 4)
        out += "=";
    return out;
}
function fromBase64(s) {
    return decompress(s, 6, function (ch) { return B64.indexOf(ch); });
}
function toUtf16(s) {
    return compress(s, 15, function (v) { return String.fromCharCode(v + 32); }) + " ";
}
function fromUtf16(s) {
    return decompress(s, 15, function (ch) { return ch.charCodeAt(0) - 32; });
}

function hash(s) {
    var h = 0x811c9dc5;
    for (var i = 0; i < s.length; i++)
        h = Math.imul(h ^ s.charCodeAt(i), 16777619);
    return h >>> 0;
}

function bad(s) {
    try {
        return JSON.stringify(fromBase64(s));
    } catch (e) {
        return e.message;
    }
}

function test() {
    var rand = rng(77);
    var words = ["stream", "chat", "emote", "raid", "follow", "clip", "vod", "live", "mod", "sub", "bits", "hype", "\u00e9t\u00e9", "\u20ac5", "\ud83d\ude00"];
    var text = [];
    for (var i = 0; i < 150; i++)
        text.push(words[Math.floor(rand() * words.length)]);
    var s = text.join(" ");
    var b64 = toBase64(s);
    var u16 = toUtf16(s);
    var ok = fromBase64(b64) === s;
    var ok2 = fromUtf16(u16) === s;
    var small = ["", "a", "aa", "aaa", "abababababab", "\u0100\u0100\u0100", "a\u1234b\u1234", "xyzxyzxyzxyzxyz"];
    var smallOk = 0;
    for (i = 0; i < small.length; i++)
        if (fromBase64(toBase64(small[i])) === small[i] && fromUtf16(toUtf16(small[i])) === small[i])
            smallOk++;
    var rep = new Array(300).join("ab");
    return [s.length, b64.length, ok, ok2, u16.length, smallOk, hash(b64), hash(u16), toBase64("aaa"), toBase64("abc"), toBase64(rep).length, fromBase64(toBase64(rep)) === rep, bad("A"), bad("QQ=="), bad("")];
}
