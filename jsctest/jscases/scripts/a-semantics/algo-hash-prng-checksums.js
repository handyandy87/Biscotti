function test() {
    var r = [];
    var s = 2463534242;
    function xorshift() { s ^= s << 13; s ^= s >>> 17; s ^= s << 5; return s >>> 0; }
    var xs = [];
    for (var i = 0; i < 5; i++)
        xs.push(xorshift());
    var tot = 0;
    for (var i = 0; i < 2000; i++)
        tot = (tot + xorshift()) >>> 0;
    r.push(xs.join(), tot);
    function mulberry32(a) { return function () { a |= 0; a = a + 0x6D2B79F5 | 0; var t = Math.imul(a ^ a >>> 15, 1 | a); t = t + Math.imul(t ^ t >>> 7, 61 | t) ^ t; return ((t ^ t >>> 14) >>> 0) / 4294967296; }; }
    var rnd = mulberry32(42);
    var rs = [];
    for (var i = 0; i < 4; i++)
        rs.push(rnd());
    var hist = [0, 0, 0, 0, 0, 0, 0, 0, 0, 0];
    for (var i = 0; i < 1500; i++)
        hist[Math.floor(rnd() * 10)]++;
    r.push(rs.join(), hist.join());
    var crcTable = [];
    for (var n = 0; n < 256; n++) {
        var c = n;
        for (var k = 0; k < 8; k++)
            c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1;
        crcTable[n] = c >>> 0;
    }
    function crc32(str) { var c = 0xFFFFFFFF; for (var i = 0; i < str.length; i++) c = crcTable[(c ^ str.charCodeAt(i)) & 255] ^ (c >>> 8); return (c ^ 0xFFFFFFFF) >>> 0; }
    r.push(crc32("").toString(16), crc32("a").toString(16), crc32("123456789").toString(16), crc32("The quick brown fox jumps over the lazy dog").toString(16), crc32("x".repeat(1000)).toString(16));
    function adler(str) { var a = 1, b = 0; for (var i = 0; i < str.length; i++) { a = (a + str.charCodeAt(i)) % 65521; b = (b + a) % 65521; } return ((b << 16) | a) >>> 0; }
    r.push(adler("Wikipedia").toString(16), adler("a".repeat(500)).toString(16));
    function fnv(str) { var h = 0x811c9dc5; for (var i = 0; i < str.length; i++) { h ^= str.charCodeAt(i); h = Math.imul(h, 16777619) >>> 0; } return h; }
    function djb2(str) { var h = 5381; for (var i = 0; i < str.length; i++) h = ((h << 5) + h + str.charCodeAt(i)) | 0; return h; }
    function murmur(key, seed) { var h = seed, len = key.length, i = 0; for (; i + 4 <= len; i += 4) { var k = key.charCodeAt(i) | key.charCodeAt(i + 1) << 8 | key.charCodeAt(i + 2) << 16 | key.charCodeAt(i + 3) << 24; k = Math.imul(k, 0xcc9e2d51); k = k << 15 | k >>> 17; k = Math.imul(k, 0x1b873593); h ^= k; h = h << 13 | h >>> 19; h = Math.imul(h, 5) + 0xe6546b64 | 0; } var k1 = 0; switch (len & 3) { case 3: k1 ^= key.charCodeAt(i + 2) << 16; case 2: k1 ^= key.charCodeAt(i + 1) << 8; case 1: k1 ^= key.charCodeAt(i); k1 = Math.imul(k1, 0xcc9e2d51); k1 = k1 << 15 | k1 >>> 17; k1 = Math.imul(k1, 0x1b873593); h ^= k1; } h ^= len; h ^= h >>> 16; h = Math.imul(h, 0x85ebca6b); h ^= h >>> 13; h = Math.imul(h, 0xc2b2ae35); h ^= h >>> 16; return h >>> 0; }
    r.push(fnv("hello").toString(16), fnv("").toString(16), djb2("hello world"), murmur("hello", 0).toString(16), murmur("The quick brown fox", 1).toString(16), murmur("abc", 123).toString(16));
    var sha = [0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0];
    function rol(x, n) { return (x << n) | (x >>> (32 - n)); }
    var w = [];
    for (var i = 0; i < 16; i++)
        w[i] = (i * 0x01010101 + 0x61626364) | 0;
    for (var i = 16; i < 80; i++)
        w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    var a = sha[0], b = sha[1], c = sha[2], d = sha[3], e = sha[4];
    for (var i = 0; i < 80; i++) {
        var f, k;
        if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999; }
        else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
        else { f = b ^ c ^ d; k = 0xCA62C1D6; }
        var t = (rol(a, 5) + f + e + k + w[i]) | 0;
        e = d; d = c; c = rol(b, 30); b = a; a = t;
    }
    r.push(((sha[0] + a) >>> 0).toString(16), ((sha[1] + b) >>> 0).toString(16), ((sha[4] + e) >>> 0).toString(16));
    var lcg = 1;
    for (var i = 0; i < 500; i++)
        lcg = (Math.imul(lcg, 1664525) + 1013904223) >>> 0;
    var lcgD = 1;
    for (var i = 0; i < 300; i++)
        lcgD = (lcgD * 16807) % 2147483647;
    r.push(lcg, lcgD);
    return r;
}
var hot = 30;
