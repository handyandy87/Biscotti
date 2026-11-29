function test() {
    var r = [];
    var a = new Float64Array([3, -0, 0, NaN, -Infinity, 1, Infinity, -1, NaN, 0, -0]);
    a.sort();
    r.push(Array.from(a).map(function (x) { return Object.is(x, -0) ? "-0" : String(x); }).join());
    var b = new Float32Array([0.5, -0, 0, -0.5, NaN, 2]);
    b.sort();
    r.push(Array.from(b).map(function (x) { return Object.is(x, -0) ? "-0" : String(x); }).join());
    var c = new Float64Array([5, 1, 4, 2, 3]);
    c.sort(function (x, y) { return y - x; });
    r.push(c.join(), new Int32Array([10, 9, 100, 1, -5, -50]).sort().join(), new Uint8Array([200, 5, 100, 255, 0]).sort().join(), new Int8Array([100, -100, 0, 127, -128]).sort().join(), new Uint32Array([4294967295, 0, 2147483648, 1]).sort().join(), new Int16Array([5, -5, 3, -3]).sort(function (x, y) { return Math.abs(x) - Math.abs(y); }).join());
    var big = new Float64Array(150);
    var seed = 7;
    for (var i = 0; i < big.length; i++) {
        seed = (Math.imul(seed, 1664525) + 1013904223) | 0;
        big[i] = seed / 1000;
    }
    var copy = Float64Array.from(big).sort();
    var ok = true;
    for (var i = 1; i < copy.length; i++)
        if (copy[i - 1] > copy[i])
            ok = false;
    r.push(ok, copy[0], copy[149]);
    var bi = new BigInt64Array([5n, -3n, 2n ** 62n, -(2n ** 63n), 0n]);
    bi.sort();
    r.push(bi.join());
    var bu = new BigUint64Array([5n, 2n ** 64n - 1n, 0n, 2n ** 63n]);
    bu.sort();
    r.push(bu.join());
    var tests = [new Int8Array([3, 1, 2]), new Float32Array([3, 1, 2])];
    r.push(tests.map(function (t) { return t.sort().join(); }), [3, 1, 2].map(function (x) { return Math.fround(x / 3); }));
    var sorted = new Float64Array([NaN, 1, NaN, 0]).sort();
    r.push(sorted.length, sorted[0], sorted[1], sorted[2] !== sorted[2], sorted[3] !== sorted[3]);
    return r;
}
var hot = 50;
