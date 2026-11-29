function test() {
    var r = [];
    var b = new BigInt64Array(4);
    var u = new BigUint64Array(4);
    var vals = [0n, -1n, 2n ** 63n, 2n ** 64n, 2n ** 64n + 5n, -(2n ** 63n) - 1n, 9007199254740993n, 2n ** 100n + 1n];
    var out = [];
    for (var i = 0; i < vals.length; i++) {
        b[i % 4] = vals[i];
        u[i % 4] = vals[i];
        out.push(b[i % 4] + "/" + u[i % 4]);
    }
    r.push(out.join(" "));
    var n = [];
    for (var i = 0; i < 4; i++) {
        b[i] = BigInt.asIntN(64, BigInt(1) << BigInt(60 + i));
        n.push(Number(b[i]), Number(u[i]), Number(b[i]) + 1);
    }
    r.push(n.join());
    r.push(Number(2n ** 63n - 1n), Number(-(2n ** 63n)), Number(2n ** 64n - 1n), Number(2n ** 53n + 1n), Number(2n ** 53n + 2n), Number(2n ** 53n + 3n), Number(-(2n ** 53n) - 1n), Number(0xfffffffffffffn), Number(0x1fffffffffffffn), Number(0x3fffffffffffffn), Number(0x20000000000001n), Number(0x20000000000003n));
    try { b[0] = 1; } catch (e) { r.push(e.constructor.name); }
    try { b[0] = "x"; } catch (e) { r.push(e.constructor.name); }
    b[0] = "12";
    b[1] = true;
    r.push(b[0], b[1], b.length, b[7]);
    try { new Uint8Array(1)[0] = 1n; } catch (e) { r.push(e.constructor.name); }
    try { BigInt64Array.from([1, 2]); } catch (e) { r.push(e.constructor.name); }
    var f = BigInt64Array.from([1n, -2n], function (x) { return x * 3n; });
    r.push(f.join(), BigInt64Array.of(7n).length, new BigInt64Array([1n, 2n]).map(function (x) { return x * x; }).join(), new BigUint64Array([-1n]).join(), Array.from(new BigInt64Array(2).fill(5n)).join(), new BigInt64Array([3n, 1n]).indexOf(1n), new BigInt64Array([3n, 1n]).includes(3n));
    var dv = new DataView(new ArrayBuffer(8));
    dv.setBigInt64(0, 0x0102030405060708n, false);
    r.push(dv.getUint8(0), dv.getUint8(7), dv.getBigUint64(0, true), dv.getBigInt64(0, false));
    r.push(parseInt("9007199254740993"), BigInt(Number.MAX_SAFE_INTEGER) + 2n, BigInt(2 ** 64), BigInt(-(2 ** 63)), BigInt(1e21));
    return r;
}
var hot = 60;
