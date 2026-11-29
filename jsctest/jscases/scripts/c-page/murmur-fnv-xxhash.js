var hot = 20;

function bytesOf(s) {
    var o = [];
    for (var i = 0; i < s.length; i++)
        o.push(s.charCodeAt(i) & 255);
    return o;
}

function murmur3(bytes, seed) {
    var h = seed >>> 0;
    var n = bytes.length, nb = n & ~3;
    var c1 = 0xcc9e2d51, c2 = 0x1b873593;
    for (var i = 0; i < nb; i += 4) {
        var k = bytes[i] | (bytes[i + 1] << 8) | (bytes[i + 2] << 16) | (bytes[i + 3] << 24);
        k = Math.imul(k, c1);
        k = (k << 15) | (k >>> 17);
        k = Math.imul(k, c2);
        h ^= k;
        h = (h << 13) | (h >>> 19);
        h = (Math.imul(h, 5) + 0xe6546b64) | 0;
    }
    var t = 0;
    switch (n & 3) {
    case 3: t ^= bytes[nb + 2] << 16;
    case 2: t ^= bytes[nb + 1] << 8;
    case 1:
        t ^= bytes[nb];
        t = Math.imul(t, c1);
        t = (t << 15) | (t >>> 17);
        t = Math.imul(t, c2);
        h ^= t;
    }
    h ^= n;
    h ^= h >>> 16;
    h = Math.imul(h, 0x85ebca6b);
    h ^= h >>> 13;
    h = Math.imul(h, 0xc2b2ae35);
    h ^= h >>> 16;
    return h >>> 0;
}

function fnv1a(bytes) {
    var h = 0x811c9dc5;
    for (var i = 0; i < bytes.length; i++)
        h = Math.imul(h ^ bytes[i], 0x01000193);
    return h >>> 0;
}
function fnv1(bytes) {
    var h = 0x811c9dc5;
    for (var i = 0; i < bytes.length; i++)
        h = Math.imul(h, 0x01000193) ^ bytes[i];
    return h >>> 0;
}

var P1 = 2654435761, P2 = 2246822519, P3 = 3266489917, P4 = 668265263, P5 = 374761393;
function rotl(x, r) { return (x << r) | (x >>> (32 - r)); }
function xxh32(bytes, seed) {
    var n = bytes.length, i = 0, h;
    function word(p) { return (bytes[p] | (bytes[p + 1] << 8) | (bytes[p + 2] << 16) | (bytes[p + 3] << 24)) >>> 0; }
    if (n >= 16) {
        var v1 = (seed + P1 + P2) >>> 0, v2 = (seed + P2) >>> 0, v3 = seed >>> 0, v4 = (seed - P1) >>> 0;
        for (; i <= n - 16; i += 16) {
            v1 = Math.imul(rotl((v1 + Math.imul(word(i), P2)) | 0, 13), P1) >>> 0;
            v2 = Math.imul(rotl((v2 + Math.imul(word(i + 4), P2)) | 0, 13), P1) >>> 0;
            v3 = Math.imul(rotl((v3 + Math.imul(word(i + 8), P2)) | 0, 13), P1) >>> 0;
            v4 = Math.imul(rotl((v4 + Math.imul(word(i + 12), P2)) | 0, 13), P1) >>> 0;
        }
        h = (rotl(v1, 1) + rotl(v2, 7) + rotl(v3, 12) + rotl(v4, 18)) >>> 0;
    } else
        h = (seed + P5) >>> 0;
    h = (h + n) >>> 0;
    for (; i <= n - 4; i += 4)
        h = Math.imul(rotl((h + Math.imul(word(i), P3)) | 0, 17), P4) >>> 0;
    for (; i < n; i++)
        h = Math.imul(rotl((h + Math.imul(bytes[i], P5)) | 0, 11), P1) >>> 0;
    h ^= h >>> 15;
    h = Math.imul(h, P2);
    h ^= h >>> 13;
    h = Math.imul(h, P3);
    h ^= h >>> 16;
    return h >>> 0;
}

function hex(n) {
    return ("0000000" + n.toString(16)).slice(-8);
}

function test() {
    var r = [];
    r.push(hex(murmur3([], 0)), hex(murmur3([], 1)), hex(murmur3(bytesOf("test"), 0)),
        hex(murmur3(bytesOf("The quick brown fox jumps over the lazy dog"), 0)));
    r.push(hex(fnv1a([])), hex(fnv1a(bytesOf("a"))), hex(fnv1a(bytesOf("foobar"))), hex(fnv1(bytesOf("a"))));
    r.push(hex(xxh32([], 0)), hex(xxh32(bytesOf("abc"), 0)));
    var s = 99;
    var buf = [];
    var h = 0;
    for (var len = 0; len < 70; len++) {
        s = (Math.imul(s, 1664525) + 1013904223) >>> 0;
        buf.push(s >>> 24);
        h = (h ^ murmur3(buf, len)) >>> 0;
        h = (Math.imul(h, 3) ^ xxh32(buf, len * 7)) >>> 0;
        h = (h ^ fnv1a(buf) ^ fnv1(buf)) >>> 0;
    }
    r.push(hex(h));
    return r;
}
