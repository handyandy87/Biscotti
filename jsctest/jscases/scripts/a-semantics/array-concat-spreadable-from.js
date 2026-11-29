function test() {
    var r = [];
    var spreadable = { length: 2, 0: "x", 1: "y", [Symbol.isConcatSpreadable]: true };
    var notSpread = [7, 8];
    notSpread[Symbol.isConcatSpreadable] = false;
    r.push([1].concat(spreadable), [1].concat(notSpread).length, [1].concat([2], [[3]], 4, "s", null, undefined), [].concat([, 1]).length, [1].concat(spreadable, notSpread).length);
    var obj = { length: 3, 0: 1, 1: 2, 2: 3 };
    r.push([0].concat(obj).length, Array.prototype.concat.call(1, 2).length, Array.prototype.concat.call("a", ["b"]).length, [].concat.apply([], [[1], [2, 3], 4]));
    var sp2 = new String("ab");
    sp2[Symbol.isConcatSpreadable] = true;
    r.push([].concat(sp2), [].concat(sp2).length);
    function* g() { yield 1; yield 2; yield 3; }
    r.push(Array.from(g()), Array.from("a\ud83d\ude00b"), Array.from(new Set([1, 1, 2])), Array.from(new Map([[1, 2], [3, 4]])), Array.from({ length: 3 }), Array.from({ length: 2, 0: "a", 1: "b" }), Array.from([1, 2, 3], function (x, i) { return x * i; }), Array.from(5), Array.from(true), Array.from(null === 1 ? 0 : []));
    r.push(Array.from(g(), function (x) { return x * 2; }), Array.from({ length: 3 }, function (_, i) { return i; }), Array.from(new Map([[1, 2]]).keys()), Array.from("abc".matchAll(/./g), function (m) { return m[0] + m.index; }));
    try { Array.from(null); } catch (e) { r.push(e.constructor.name); }
    try { Array.from([1], 5); } catch (e) { r.push(e.constructor.name); }
    var custom = { [Symbol.iterator]: function () { var i = 0; return { next: function () { return i < 3 ? { value: i++ * 10, done: false } : { value: 99, done: true }; } }; } };
    r.push(Array.from(custom), [...custom], Math.max(...custom));
    function C(n) { this.made = n; }
    var viaC = Array.from.call(C, { length: 2, 0: "p", 1: "q" });
    r.push(viaC instanceof C, viaC.made, viaC.length, viaC[1]);
    r.push(Array.of.call(C, 1, 2, 3).length, Array.isArray(Array.of()), Array.isArray({ length: 0 }), Array.isArray(Array.prototype));
    return r;
}
var hot = 60;
