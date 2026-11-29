var hot = 20;

var TABLE = (function () {
    var t = new Array(256);
    for (var n = 0; n < 256; n++) {
        var c = n;
        for (var k = 0; k < 8; k++)
            c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1;
        t[n] = c >>> 0;
    }
    return t;
})();

function crc32(bytes, start) {
    var c = start === undefined ? 0xFFFFFFFF : (start ^ 0xFFFFFFFF) >>> 0;
    for (var i = 0; i < bytes.length; i++)
        c = TABLE[(c ^ bytes[i]) & 255] ^ (c >>> 8);
    return (c ^ 0xFFFFFFFF) >>> 0;
}

function crc32Bitwise(bytes) {
    var c = 0xFFFFFFFF;
    for (var i = 0; i < bytes.length; i++) {
        c ^= bytes[i];
        for (var k = 0; k < 8; k++)
            c = (c >>> 1) ^ (0xEDB88320 & -(c & 1));
    }
    return (c ^ 0xFFFFFFFF) >>> 0;
}

function adler32(bytes) {
    var a = 1, b = 0;
    for (var i = 0; i < bytes.length; i++) {
        a = (a + bytes[i]) % 65521;
        b = (b + a) % 65521;
    }
    return ((b << 16) | a) >>> 0;
}

function ascii(s) {
    var o = [];
    for (var i = 0; i < s.length; i++)
        o.push(s.charCodeAt(i));
    return o;
}

function hex(n) {
    return ("0000000" + n.toString(16)).slice(-8);
}

function test() {
    var s = 12345;
    var buf = [];
    for (var i = 0; i < 4000; i++) {
        s ^= s << 13;
        s ^= s >>> 17;
        s ^= s << 5;
        buf.push(s & 255);
    }
    var all = [0xFF, 0xFF, 0xFF, 0xFF];
    var left = buf.slice(0, 1500), right = buf.slice(1500);
    var r = [hex(crc32(ascii("123456789"))), hex(crc32([])), hex(crc32(ascii("The quick brown fox jumps over the lazy dog"))),
        hex(adler32(ascii("Wikipedia"))), hex(adler32([])), hex(crc32(all)),
        hex(crc32(buf)), hex(crc32Bitwise(buf.slice(0, 500))), hex(crc32(buf.slice(0, 500))),
        hex(crc32(right, crc32(left))) === hex(crc32(buf)), hex(adler32(buf)), hex(adler32(all.concat(all, all, all, all)))];
    var big = [];
    for (i = 0; i < 6000; i++)
        big.push(255);
    r.push(hex(adler32(big)));
    return r;
}
