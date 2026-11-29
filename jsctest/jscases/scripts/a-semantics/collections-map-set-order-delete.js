function test() {
    var r = [];
    var m = new Map();
    m.set("b", 1).set("a", 2).set(3, "n").set("3", "s").set(NaN, "nan").set(-0, "zero").set(null, "null").set(undefined, "undef");
    r.push(m.size, m.get(NaN), m.get(0), m.get(+0), m.get(-0), m.has("3"), m.get(3), m.get(null), m.get(undefined), m.get(), [...m.keys()].map(function (k) { return Object.is(k, -0) ? "-0" : String(k); }).join(), Object.is([...m.keys()][5], 0));
    m.set("b", 100);
    m.delete("a");
    m.set("a", 200);
    r.push([...m.entries()].map(function (e) { return e[0] + "=" + e[1]; }).join(), m.delete("zz"), m.delete(NaN), m.size);
    var s = new Set([3, 1, 2, 3, NaN, NaN, 0, -0, "1", 1]);
    r.push(s.size, [...s].map(function (v) { return Object.is(v, -0) ? "-0" : String(v); }).join(), s.has(-0), s.has(NaN), s.add(5) === s, s.delete(1), s.delete(1), [...s].join(), [...s.entries()][0].join(), s.keys === s.values);
    var m2 = new Map([[1, "a"], [2, "b"], [3, "c"], [4, "d"]]);
    var seen = [];
    m2.forEach(function (v, k, mm) {
        seen.push(k);
        if (k === 1)
            mm.delete(2);
        if (k === 3)
            mm.set(5, "e");
        if (k === 4)
            mm.delete(4);
    });
    r.push(seen.join(), [...m2.keys()].join());
    var s2 = new Set([1, 2, 3]);
    var order = [];
    for (var v of s2) {
        order.push(v);
        if (v === 1) {
            s2.delete(1);
            s2.add(1);
        }
        if (order.length > 10)
            break;
    }
    r.push(order.join());
    var s3 = new Set([1, 2, 3]);
    var out = [];
    s3.forEach(function (v) { out.push(v); if (v < 3) s3.add(v + 10); if (out.length > 20) throw 1; });
    r.push(out.join());
    var m3 = new Map([[1, 1], [2, 2], [3, 3]]);
    var it = m3.entries();
    it.next();
    m3.clear();
    m3.set(9, 9);
    r.push(JSON.stringify(it.next()), JSON.stringify(it.next()), m3.size);
    var m4 = new Map();
    for (var i = 0; i < 200; i++)
        m4.set("k" + i, i);
    for (var i = 0; i < 200; i += 2)
        m4.delete("k" + i);
    for (var i = 0; i < 50; i++)
        m4.set("n" + i, i);
    r.push(m4.size, [...m4.keys()].slice(0, 3).join(), [...m4.keys()].slice(-2).join(), m4.get("k199"), m4.get("k198"));
    var objKeys = new Map();
    var k1 = {}, k2 = {}, k3 = function () {};
    objKeys.set(k1, 1).set(k2, 2).set(k3, 3).set(k1, 10);
    r.push(objKeys.get(k1), objKeys.get({}), objKeys.size, objKeys.get(k3));
    r.push(new Map([[1, 2]]).size, new Set("hello").size, [...new Set("hello")].join(""), new Map(Object.entries({ a: 1 })).get("a"), Object.fromEntries(new Map([["x", 1]])).x, new Set([[1], [1]]).size, new Map().set(1, 2).get(1), Map.prototype.set.length, Map.length, Set.length, typeof Map.prototype[Symbol.iterator], Map.prototype[Symbol.iterator] === Map.prototype.entries, Set.prototype[Symbol.iterator] === Set.prototype.values);
    try { Map(); } catch (e) { r.push(e.constructor.name); }
    try { new Map([1]); } catch (e) { r.push(e.constructor.name); }
    try { new Set(5); } catch (e) { r.push(e.constructor.name); }
    try { Map.prototype.get.call({}, 1); } catch (e) { r.push(e.constructor.name); }
    var grouped = new Map();
    [1, 2, 3, 4, 5, 6].forEach(function (n) { var k = n % 3; grouped.set(k, (grouped.get(k) || []).concat(n)); });
    r.push(JSON.stringify([...grouped]));
    return r;
}
var hot = 40;
