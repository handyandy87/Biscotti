function test() {
    var r = [];
    var vals = [0n, 1n, -1n, 127n, 128n, 255n, 256n, 2n ** 31n, 2n ** 32n - 1n, 2n ** 63n - 1n, 2n ** 63n, -(2n ** 63n), -(2n ** 63n) - 1n, 2n ** 64n - 1n, 2n ** 64n, 2n ** 64n + 5n, 2n ** 100n + 12345n, -(2n ** 100n)];
    var a = [], b = [], c = [], d = [];
    for (var i = 0; i < vals.length; i++) {
        a.push(BigInt.asIntN(64, vals[i]));
        b.push(BigInt.asUintN(64, vals[i]));
        c.push(BigInt.asIntN(8, vals[i]));
        d.push(BigInt.asUintN(32, vals[i]));
    }
    r.push(a.join(), b.join(), c.join(), d.join());
    r.push(BigInt.asIntN(0, 5n), BigInt.asUintN(0, 5n), BigInt.asIntN(1, 1n), BigInt.asIntN(1, 2n), BigInt.asUintN(1, -1n), BigInt.asIntN(65, 2n ** 64n), BigInt.asIntN(128, 2n ** 127n));
    r.push(Number(BigInt.asIntN(64, 2n ** 63n)), Number(BigInt.asUintN(64, -1n)), Number(2n ** 53n + 1n), Number(2n ** 1024n), Number(-(2n ** 1024n)), Number(2n ** 63n - 1n), Number(2n ** 64n - 1n));
    r.push(Number(9007199254740993n), Number(9007199254740995n), Number(-9007199254740993n), Number(2n ** 53n + 3n));
    var x = 0x7fffffffffffffffn;
    x += 1n;
    r.push(BigInt.asIntN(64, x), BigInt.asUintN(64, x * 2n), BigInt.asIntN(64, x * x));
    var f = BigInt.asUintN(64, 0xcbf29ce484222325n);
    for (var i = 0; i < 20; i++) {
        f ^= BigInt(i);
        f = BigInt.asUintN(64, f * 0x100000001b3n);
    }
    r.push(f, f.toString(16));
    r.push(Number(BigInt.asUintN(32, 2n ** 40n + 7n)), parseInt(BigInt.asUintN(53, -1n).toString()), BigInt(Number.MAX_SAFE_INTEGER) + 2n);
    return r;
}
var hot = 60;
