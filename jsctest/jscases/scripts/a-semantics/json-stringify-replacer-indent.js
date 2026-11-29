function test() {
    var r = [];
    var o = { b: 1, a: [1, { c: 2, d: undefined, e: function () {}, f: Symbol("s") }, undefined, function () {}, null], z: "x", n: null, u: undefined, nan: NaN, inf: -Infinity, neg: -0, date: new Date(0), nested: { deep: { deeper: [] , obj: {} } } };
    r.push(JSON.stringify(o), JSON.stringify(o, null, 2), JSON.stringify(o, null, "--"), JSON.stringify(o, null, 20).length, JSON.stringify(o, null, "abcdefghijklmnop").length, JSON.stringify([], null, 2), JSON.stringify({}, null, 2), JSON.stringify([[]], null, 1), JSON.stringify([1], null, 0), JSON.stringify([1], null, ""), JSON.stringify([1, 2], null, 3.9), JSON.stringify([1], null, -5), JSON.stringify([1], null, new Number(1)), JSON.stringify([1], null, new String("ab")));
    r.push(JSON.stringify(o, ["a", "z", "b", "a", 1, "nested"]), JSON.stringify(o, ["nested", "deep"]), JSON.stringify({ 1: "a", 2: "b" }, [2]), JSON.stringify({ a: { b: 1, c: 2 } }, ["a", "c"]), JSON.stringify([{ a: 1, b: 2 }], ["b"]), JSON.stringify({ a: 1 }, []), JSON.stringify({ a: 1 }, [new String("a"), new Number(1)]));
    var calls = [];
    JSON.stringify({ a: [1, { b: 2 }], c: 3 }, function (k, v) { calls.push(k + ":" + (typeof v === "object" ? (Array.isArray(v) ? "arr" : "obj") : v)); return v; });
    r.push(calls.join(" "));
    r.push(JSON.stringify({ a: 1, b: 2, c: 3 }, function (k, v) { return k === "b" ? undefined : typeof v === "number" ? v * 10 : v; }), JSON.stringify([1, 2], function (k, v) { return k === "" ? v : v + 1; }), JSON.stringify("x", function (k, v) { return v + "!"; }), JSON.stringify({ a: 1 }, function () { return undefined; }), JSON.stringify({ a: 1 }, function (k, v) { return k === "" ? [1, 2] : v; }), JSON.stringify({ a: 5 }, function (k, v) { return this === undefined ? "u" : v; }));
    var holder = [];
    JSON.stringify({ x: { y: 1 } }, function (k, v) { holder.push(typeof this + (Array.isArray(this) ? "A" : "")); return v; });
    r.push(holder.join());
    r.push(JSON.stringify({ toJSON: function () { return { replaced: 1 }; } }), JSON.stringify({ a: { toJSON: function (k) { return "key:" + k; } } }), JSON.stringify([{ toJSON: function (k) { return typeof k + k; } }]), JSON.stringify({ toJSON: function () { return undefined; } }), JSON.stringify({ a: { toJSON: function () { return undefined; } } }), JSON.stringify({ toJSON: 5, v: 1 }), JSON.stringify(new Date(86400000)), JSON.stringify({ d: new Date(1e12) }), JSON.stringify({ toJSON: function () { return this.v; }, v: 9 }));
    r.push(JSON.stringify(undefined), JSON.stringify(function () {}), JSON.stringify(Symbol()), JSON.stringify(null), JSON.stringify(1), JSON.stringify("s"), JSON.stringify(true), JSON.stringify(NaN), JSON.stringify(Infinity), JSON.stringify(-0), JSON.stringify(new Number(3)), JSON.stringify(new String("s")), JSON.stringify(new Boolean(false)), JSON.stringify(Object(1n) instanceof Object), JSON.stringify([undefined, function () {}, Symbol()]), JSON.stringify({ [Symbol("k")]: 1 }), JSON.stringify(new Map([[1, 2]])), JSON.stringify(new Set([1])), JSON.stringify(/x/), JSON.stringify(new Error("e")), JSON.stringify(Object.create({ inherited: 1 })), JSON.stringify([,]), JSON.stringify(new Int8Array([1, 2])), JSON.stringify(Object.assign(Object.create(null), { a: 1 })));
    var cyc = { name: "c" };
    cyc.self = cyc;
    var cyc2 = { a: [] };
    cyc2.a.push({ back: cyc2 });
    var shared = { s: 1 };
    r.push((function () { try { JSON.stringify(cyc); } catch (e) { return e.constructor.name; } })(), (function () { try { JSON.stringify(cyc2); } catch (e) { return e.constructor.name; } })(), JSON.stringify({ a: shared, b: shared }), JSON.stringify([shared, shared]), (function () { try { JSON.stringify({ a: 1n }); } catch (e) { return e.constructor.name; } })(), (function () { var arr = []; arr[0] = arr; try { JSON.stringify(arr); } catch (e) { return e.constructor.name; } })());
    var deep = {};
    var cur = deep;
    for (var i = 0; i < 60; i++) {
        cur.n = {};
        cur = cur.n;
    }
    r.push(JSON.stringify(deep).length, JSON.stringify(deep, null, 1).length);
    return r;
}
var hot = 20;
