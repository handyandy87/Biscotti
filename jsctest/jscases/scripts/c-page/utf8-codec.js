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

function encode(str) {
    var out = [];
    for (var i = 0; i < str.length; i++) {
        var c = str.charCodeAt(i);
        if (c >= 0xD800 && c <= 0xDBFF && i + 1 < str.length) {
            var d = str.charCodeAt(i + 1);
            if (d >= 0xDC00 && d <= 0xDFFF) {
                c = 0x10000 + ((c - 0xD800) << 10) + (d - 0xDC00);
                i++;
            }
        }
        if (c >= 0xD800 && c <= 0xDFFF)
            c = 0xFFFD;
        if (c < 0x80)
            out.push(c);
        else if (c < 0x800)
            out.push(0xC0 | (c >> 6), 0x80 | (c & 63));
        else if (c < 0x10000)
            out.push(0xE0 | (c >> 12), 0x80 | ((c >> 6) & 63), 0x80 | (c & 63));
        else
            out.push(0xF0 | (c >> 18), 0x80 | ((c >> 12) & 63), 0x80 | ((c >> 6) & 63), 0x80 | (c & 63));
    }
    return out;
}

function decode(bytes) {
    var out = [];
    var cp = 0, needed = 0, seen = 0, lower = 0x80, upper = 0xBF;
    function emit(c) {
        if (c > 0xFFFF) {
            c -= 0x10000;
            out.push(String.fromCharCode(0xD800 + (c >> 10), 0xDC00 + (c & 0x3FF)));
        } else
            out.push(String.fromCharCode(c));
    }
    for (var i = 0; i < bytes.length; i++) {
        var b = bytes[i];
        if (needed === 0) {
            if (b <= 0x7F)
                emit(b);
            else if (b >= 0xC2 && b <= 0xDF) {
                needed = 1;
                cp = b & 0x1F;
            } else if (b >= 0xE0 && b <= 0xEF) {
                if (b === 0xE0)
                    lower = 0xA0;
                if (b === 0xED)
                    upper = 0x9F;
                needed = 2;
                cp = b & 0xF;
            } else if (b >= 0xF0 && b <= 0xF4) {
                if (b === 0xF0)
                    lower = 0x90;
                if (b === 0xF4)
                    upper = 0x8F;
                needed = 3;
                cp = b & 7;
            } else
                emit(0xFFFD);
        } else if (b < lower || b > upper) {
            cp = needed = seen = 0;
            lower = 0x80;
            upper = 0xBF;
            i--;
            emit(0xFFFD);
        } else {
            lower = 0x80;
            upper = 0xBF;
            cp = (cp << 6) | (b & 0x3F);
            if (++seen === needed) {
                emit(cp);
                cp = needed = seen = 0;
            }
        }
    }
    if (needed !== 0)
        emit(0xFFFD);
    return out.join("");
}

function codes(s) {
    var o = [];
    for (var i = 0; i < s.length; i++)
        o.push(s.charCodeAt(i).toString(16));
    return o.join(" ");
}

function test() {
    var rand = rng(8);
    var r = [];
    r.push(encode("A\u00e9\u20ac\ud83d\ude00").join(","));
    r.push(codes(decode([0x41, 0xC3, 0xA9, 0xE2, 0x82, 0xAC, 0xF0, 0x9F, 0x98, 0x80])));
    r.push(codes(decode([0xC0, 0x80])), codes(decode([0xE0, 0x80, 0x80])), codes(decode([0xF0, 0x9F, 0x98])),
        codes(decode([0xED, 0xA0, 0x80])), codes(decode([0xF4, 0x90, 0x80, 0x80])), codes(decode([0xFF, 0x41, 0x80])),
        codes(decode([0xE2, 0x82])), codes(decode([0xE2, 0x41])));
    r.push(encode("a\ud800b").join(","), encode("\udc00").join(","), encode("\ud83d").join(","));
    var good = 0, viaUri = 0, h = 0;
    for (var n = 0; n < 40; n++) {
        var chars = [];
        var len = Math.floor(rand() * 30);
        for (var i = 0; i < len; i++) {
            var p = rand();
            var c;
            if (p < 0.4)
                c = Math.floor(rand() * 0x80);
            else if (p < 0.6)
                c = 0x80 + Math.floor(rand() * 0x780);
            else if (p < 0.85) {
                c = 0x800 + Math.floor(rand() * 0xF000);
                if (c >= 0xD800 && c <= 0xDFFF)
                    c = 0xFFFD;
            } else
                c = 0x10000 + Math.floor(rand() * 0x100000);
            chars.push(c);
        }
        var s = chars.map(function (c) { return String.fromCodePoint(c); }).join("");
        var bytes = encode(s);
        if (decode(bytes) === s)
            good++;
        var ref = unescape(encodeURIComponent(s));
        var same = ref.length === bytes.length;
        for (i = 0; same && i < bytes.length; i++)
            same = ref.charCodeAt(i) === bytes[i];
        if (same)
            viaUri++;
        var pct = bytes.map(function (b) { return "%" + (b < 16 ? "0" : "") + b.toString(16); }).join("");
        if (decodeURIComponent(pct) === s)
            viaUri++;
        for (i = 0; i < bytes.length; i++)
            h = Math.imul(h ^ bytes[i], 16777619);
    }
    var junk = [];
    for (i = 0; i < 300; i++)
        junk.push(Math.floor(rand() * 256));
    var dec = decode(junk);
    var fffd = 0;
    for (i = 0; i < dec.length; i++)
        if (dec.charCodeAt(i) === 0xFFFD)
            fffd++;
    r.push(good, viaUri, h >>> 0, dec.length, fffd, encode(dec).length);
    return r;
}
