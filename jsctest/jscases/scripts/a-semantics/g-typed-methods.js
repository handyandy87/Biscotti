var hot = 50;

function show(a) {
    return Array.prototype.join.call(a, ",");
}

function test() {
    var r = [];
    var kinds = [Int8Array, Uint8Array, Uint8ClampedArray, Int16Array, Uint16Array, Int32Array, Uint32Array, Float32Array, Float64Array];
    for (var k = 0; k < kinds.length; k++) {
        var T = kinds[k];
        var a = new T([9, 3, 7, 1, 8, 2, 6, 4, 5, 0]);
        var b = new T(a);
        b.copyWithin(0, 5);
        r.push(show(b));
        b = new T(a);
        b.copyWithin(2, 0, 6);
        r.push(show(b));
        b = new T(a);
        b.copyWithin(-3, -9, -6);
        r.push(show(b));
        var sorted = a.toSorted();
        r.push(show(sorted), show(a), sorted !== a, sorted.constructor === T);
        r.push(show(a.toSorted(function (x, y) { return y - x; })));
        var rev = a.toReversed();
        r.push(show(rev), show(a));
        var w = a.with(2, 100);
        r.push(show(w), show(a));
        r.push(show(a.with(-1, 42)));
        try {
            a.with(10, 1);
        } catch (e) {
            r.push(e.name);
        }
        r.push(a.findLast(function (x) { return x < 5; }), a.findLastIndex(function (x) { return x < 5; }));
        r.push(a.findLast(function (x) { return x > 1000; }), a.findLastIndex(function (x) { return x > 1000; }));
        r.push(a.at(-1), a.at(0), a.at(20));
    }
    return r;
}
