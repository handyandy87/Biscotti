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

var STD = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
var URL_SAFE = STD.slice(0, 62) + "-_";

function enc(bytes, alphabet, pad) {
    var out = "";
    var i = 0;
    for (; i + 2 < bytes.length; i += 3) {
        var n = (bytes[i] << 16) | (bytes[i + 1] << 8) | bytes[i + 2];
        out += alphabet[n >> 18] + alphabet[(n >> 12) & 63] + alphabet[(n >> 6) & 63] + alphabet[n & 63];
    }
    var rest = bytes.length - i;
    if (rest === 1) {
        var m = bytes[i] << 16;
        out += alphabet[m >> 18] + alphabet[(m >> 12) & 63] + (pad ? "==" : "");
    } else if (rest === 2) {
        var q = (bytes[i] << 16) | (bytes[i + 1] << 8);
        out += alphabet[q >> 18] + alphabet[(q >> 12) & 63] + alphabet[(q >> 6) & 63] + (pad ? "=" : "");
    }
    return out;
}

var table = {};
for (var ti = 0; ti < 64; ti++) {
    table[STD[ti]] = ti;
    table[URL_SAFE[ti]] = ti;
}

function dec(text) {
    text = text.replace(/=+$/, "");
    if (text.length % 4 === 1)
        throw new Error("bad length");
    var out = [];
    var acc = 0, bits = 0;
    for (var i = 0; i < text.length; i++) {
        var v = table[text[i]];
        if (v === undefined)
            throw new Error("bad char " + text[i]);
        acc = (acc << 6) | v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push((acc >> bits) & 255);
            acc &= (1 << bits) - 1;
        }
    }
    return out;
}

function bytesOf(s) {
    var o = [];
    for (var i = 0; i < s.length; i++)
        o.push(s.charCodeAt(i));
    return o;
}
function strOf(b) {
    return String.fromCharCode.apply(null, b);
}

function test() {
    var rand = rng(64);
    var r = [];
    var vectors = ["", "f", "fo", "foo", "foob", "fooba", "foobar"];
    r.push(vectors.map(function (v) { return enc(bytesOf(v), STD, true); }).join(","));
    r.push(vectors.map(function (v) { return enc(bytesOf(v), STD, false); }).join(","));
    r.push(enc([0xfb, 0xff], STD, true), enc([0xfb, 0xff], URL_SAFE, false), enc([0xfb, 0xef, 0xbe], URL_SAFE, true));
    r.push(strOf(dec("SGVsbG8sIFdvcmxkIQ==")), strOf(dec("SGVsbG8sIFdvcmxkIQ")), strOf(dec("-_8")), dec("+/8=").join(","));
    var ok = 0, urlOk = 0, native = 0, h = 0;
    for (var n = 0; n < 60; n++) {
        var len = Math.floor(rand() * 50);
        var bytes = [];
        for (var i = 0; i < len; i++)
            bytes.push(Math.floor(rand() * 256));
        var a = enc(bytes, STD, true), b = enc(bytes, URL_SAFE, false);
        if (dec(a).join() === bytes.join())
            ok++;
        if (dec(b).join() === bytes.join())
            urlOk++;
        if (a.length === Math.ceil(len / 3) * 4 && b.length === Math.ceil(len * 4 / 3))
            native++;
        if (typeof btoa === "function" && btoa(strOf(bytes)) !== a)
            native--;
        for (i = 0; i < a.length; i++)
            h = Math.imul(h ^ a.charCodeAt(i), 16777619);
    }
    r.push(ok, urlOk, native, h >>> 0);
    var errs = [];
    ["A", "AB$D", "abcde"].forEach(function (bad) {
        try { dec(bad); errs.push("ok"); } catch (e) { errs.push(e.message); }
    });
    r.push(errs.join("|"));
    return r;
}
