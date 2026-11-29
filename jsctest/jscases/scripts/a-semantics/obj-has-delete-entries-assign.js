function test() {
    var r = [];
    var o = { a: 1, b: undefined, c: null };
    var child = Object.create(o);
    child.d = 4;
    r.push("a" in child, child.hasOwnProperty("a"), "b" in o, o.hasOwnProperty("b"), Object.hasOwn(child, "d"), Object.hasOwn(child, "a"), "toString" in o, "length" in [], 0 in [1], 1 in [1], "x" in { x: undefined });
    var del = { x: 1, y: 2 };
    r.push(delete del.x, delete del.nope, delete del["y"], JSON.stringify(del), delete [].length, (function () { var a = [1, 2, 3]; delete a[1]; return a.length + ":" + (1 in a); })());
    var cnt = 0;
    var tgt = { set x(v) { cnt += v; }, y: 1 };
    var src = { x: 5, y: 2, z: 3 };
    Object.assign(tgt, src, null, undefined, "ab", [9]);
    r.push(cnt, JSON.stringify(tgt), Object.assign({}, "xy", 5, true).hasOwnProperty("1"));
    try { Object.assign(Object.freeze({ a: 1 }), { a: 2 }); } catch (e) { r.push(e.constructor.name); }
    try { Object.assign(null, {}); } catch (e) { r.push(e.constructor.name); }
    var ent = Object.entries({ b: 2, a: 1, 1: "x" });
    r.push(ent.join(";"), Object.fromEntries(ent).b, JSON.stringify(Object.fromEntries(new Map([["k", 1], ["j", 2]]))), JSON.stringify(Object.fromEntries([["a", 1], ["a", 2]])), Object.entries("hi").join(";"), Object.values("hi").join(), Object.keys([5, 6]).join(), Object.entries([7]).join());
    try { Object.fromEntries([1]); } catch (e) { r.push(e.constructor.name); }
    try { Object.fromEntries(5); } catch (e) { r.push(e.constructor.name); }
    var getterCalls = [];
    var withGetters = { get a() { getterCalls.push("a"); return 1; }, b: 2, get c() { getterCalls.push("c"); return 3; } };
    var spread = { ...withGetters, extra: 4 };
    r.push(JSON.stringify(spread), getterCalls.join(), Object.getOwnPropertyDescriptor(spread, "a").value, typeof Object.getOwnPropertyDescriptor(spread, "a").get);
    var sym = Symbol("s");
    var sp2 = { ...{ [sym]: 1, a: 2 }, ..."hi", ...null, ...[8], ...5 };
    r.push(Object.keys(sp2).join(), sp2[sym], JSON.stringify({ ...{ a: 1 }, a: 2, ...{ a: 3 } }));
    var protoSpread = { ...Object.create({ inherited: 1 }), own: 2 };
    r.push(JSON.stringify(protoSpread));
    var ordering = { z: 1, ...{ a: 1, z: 2 }, b: 1 };
    r.push(Object.keys(ordering).join(), ordering.z);
    var copy = Object.assign(Object.create({ p: 1 }), { q: 2 });
    r.push(copy.p, Object.keys(copy).join());
    var big = {};
    for (var i = 0; i < 40; i++)
        big["p" + i] = i;
    var cp = { ...big };
    delete cp.p5;
    r.push(Object.keys(cp).length, Object.keys(big).length, Object.entries(cp).slice(4, 7).join(";"), cp.p39);
    return r;
}
var hot = 50;
