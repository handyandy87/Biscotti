function test() {
    var r = [];
    var counts = [0, 1, 31, 32, 33, 63, 64, -1, -31, -32, 1.9, 2 ** 32 + 1, NaN];
    var bases = [1, -1, 0x7fffffff, -0x80000000, 0x12345678, -0x12345678, 0xffffffff, 255];
    for (var i = 0; i < bases.length; i++) {
        var a = [], b = [], c = [];
        for (var j = 0; j < counts.length; j++) {
            a.push(bases[i] << counts[j]);
            b.push(bases[i] >> counts[j]);
            c.push(bases[i] >>> counts[j]);
        }
        r.push(a.join(), b.join(), c.join());
    }
    var x = -8;
    x >>= 1;
    var y = -8;
    y >>>= 1;
    var z = 1;
    z <<= 31;
    var w = 1;
    w <<= 32;
    r.push(x, y, z, w);
    r.push(-1 >>> 0, -1 >>> 31, -1 >>> 32, -1 >>> 1, (-1 >>> 0) >> 0, 0xffffffff >>> 28, 1 << 31 >>> 31);
    r.push(5 >> 33, 5 << -1, 5 >>> -1, -5 >> -1);
    var s = 0;
    for (var i = 0; i < 100; i++)
        s ^= (i << (i & 31)) + (i >>> (i % 7)) + ((-i) >> (i % 5));
    r.push(s);
    return r;
}
var hot = 40;
