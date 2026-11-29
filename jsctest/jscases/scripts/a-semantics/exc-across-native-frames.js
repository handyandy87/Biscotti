function test() {
    var r = [];
    function T(f) {
        try { f(); return "no"; } catch (e) { return e && e.tag !== undefined ? "tag" + e.tag : (e && e.constructor ? e.constructor.name : typeof e); }
    }
    function boom(tag) { throw { tag: tag }; }
    r.push(T(function () { [1, 2, 3].map(function (x) { if (x === 2) boom("map"); return x; }); }));
    r.push(T(function () { [3, 1, 2].sort(function (a, b) { boom("sort"); }); }));
    r.push(T(function () { JSON.parse("[1,2,3]", function (k, v) { if (v === 2) boom("reviver"); return v; }); }));
    r.push(T(function () { JSON.stringify({ toJSON: function () { boom("toJSON"); } }); }));
    r.push(T(function () { JSON.stringify({ a: 1 }, function (k, v) { if (k === "a") boom("replacer"); return v; }); }));
    r.push(T(function () { return ({ get x() { boom("getter"); } }).x; }));
    r.push(T(function () { ({ set x(v) { boom("setter"); } }).x = 1; }));
    r.push(T(function () { return { valueOf: function () { boom("valueOf"); } } * 2; }));
    r.push(T(function () { return "" + { toString: function () { boom("toString"); } }; }));
    r.push(T(function () { return { [Symbol.toPrimitive]: function () { boom("toPrimitive"); } } + 1; }));
    r.push(T(function () { "abc".replace(/b/, function () { boom("replace"); }); }));
    r.push(T(function () { Reflect.apply(function () { boom("reflect"); }, null, []); }));
    r.push(T(function () { [1, 2].forEach(function () { boom("forEach"); }); }));
    r.push(T(function () { [1, 2].reduce(function () { boom("reduce"); }); }));
    r.push(T(function () { new Proxy({}, { get: function () { boom("proxy"); } }).x; }));
    r.push(T(function () { Function.prototype.call.call(function () { boom("call"); }); }));
    r.push(T(function () { new Map([[1, 2]]).forEach(function () { boom("mapForEach"); }); }));
    r.push(T(function () { Array.from({ length: 2 }, function () { boom("from"); }); }));
    r.push(T(function () { new Set({ [Symbol.iterator]: function () { boom("iter"); } }); }));
    r.push(T(function () { String.prototype.replace.call("x", "x", function () { boom("strReplace"); }); }));
    r.push(T(function () { [1, 2, 3].findIndex(function () { boom("find"); }); }));
    r.push(T(function () { Object.defineProperty({}, "x", { get: function () { boom("desc"); } }).x; }));
    r.push(T(function () { return new (class { constructor() { boom("ctor"); } })(); }));
    r.push(T(function () { return `${{ toString: function () { boom("template"); } }}`; }));
    r.push(T(function () { return [1, 2, 3].join({ toString: function () { boom("join"); } }); }));
    r.push(T(function () { return Math.max(1, { valueOf: function () { boom("max"); } }); }));
    r.push(T(function () { return new Date({ valueOf: function () { boom("date"); } }); }));
    r.push(T(function () { null.x; }), T(function () { undefined(); }), T(function () { new 5; }), T(function () { [].reduce(function () {}); }), T(function () { new Array(-1); }), T(function () { "x".repeat(-1); }), T(function () { x.y; var x; }), T(function () { ({}).x.y; }), T(function () { Symbol() + ""; }), T(function () { BigInt(1.5); }), T(function () { 1n + 1; }), T(function () { decodeURIComponent("%"); }), T(function () { new RegExp("("); }), T(function () { JSON.parse("{"); }), T(function () { Object.defineProperty(1, "x", {}); }));
    var count = 0;
    for (var i = 0; i < 20; i++) {
        try {
            [1, 2, 3].forEach(function (x) { if (x === 2 && i % 2) throw i; count++; });
        } catch (e) {
            count += 100;
        }
    }
    r.push(count);
    return r;
}
var hot = 40;
