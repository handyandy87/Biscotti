function test() {
    var r = [];
    r.push(Math.imul(0x7fffffff, 0x7fffffff), Math.imul(-0x80000000, -1), Math.imul(0xffffffff, 5), Math.imul(65536, 65536), Math.imul(65537, 65537), Math.imul(2 ** 32 + 3, 7), Math.imul(1.9, 3.9), Math.imul(NaN, 5), Math.imul(), Math.imul(-5, 3), Math.imul(0x12345678, 0x9abcdef0));
    r.push(Math.clz32(0), Math.clz32(1), Math.clz32(-1), Math.clz32(0x80000000), Math.clz32(0x7fffffff), Math.clz32(2 ** 32), Math.clz32(0.5), Math.clz32(NaN), Math.clz32(), Math.clz32(-0), Math.clz32(255), Math.clz32(256), Math.clz32("8"), Math.clz32(2 ** 31 + 0.5));
    var h = 0x811c9dc5;
    for (var i = 0; i < 300; i++) {
        h ^= i & 255;
        h = Math.imul(h, 0x01000193);
    }
    r.push(h, h >>> 0);
    var c = 0;
    for (var i = 0; i < 300; i++)
        c += Math.clz32(i * 3001);
    r.push(c);
    var s = 0;
    for (var i = -50; i < 50; i++)
        s = (s + Math.imul(i, i * 99991 + 7)) | 0;
    r.push(s);
    return r;
}
var hot = 100;
