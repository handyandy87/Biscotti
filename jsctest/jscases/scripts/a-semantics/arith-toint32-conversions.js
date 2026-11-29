function test() {
    var r = [];
    var vals = [2 ** 32 + 5, -(2 ** 31) - 1, 1e20, NaN, 1.9, -1.9, 2 ** 31, -(2 ** 31), 2 ** 32, 2 ** 53, 2 ** 53 + 2, -(2 ** 53), 1e10, -1e10, 4294967295.5, 2147483647.9, -2147483648.9, 0.9999, -0.9999, Infinity, -Infinity, 1e300, -1e300, 5e-324, 123456789012345680000, 4503599627370497, 2 ** 52 + 0.5];
    for (var i = 0; i < vals.length; i++) {
        var v = vals[i];
        r.push(v | 0);
    }
    var u = [];
    for (var i = 0; i < vals.length; i++)
        u.push(vals[i] >>> 0);
    r.push(u.join(","));
    var w = [];
    for (var i = 0; i < vals.length; i++)
        w.push(~~vals[i], vals[i] ^ 0, vals[i] & -1, (vals[i] << 0), (vals[i] >> 0));
    r.push(w.join(","));
    r.push("12" | 0, "0x10" | 0, "1e3" | 0, " 7 " | 0, "abc" | 0, null | 0, undefined | 0, true | 0, [] | 0, [5] | 0, [1, 2] | 0, {} | 0, "-1" >>> 0);
    r.push(0x80000000 | 0, 0xffffffff | 0, 0xfffffffff | 0, 0x100000000 | 0, 0x100000001 | 0);
    var acc = 0;
    for (var i = 0; i < 200; i++)
        acc = (acc + i * 40503456) | 0;
    r.push(acc);
    return r;
}
var hot = 100;
