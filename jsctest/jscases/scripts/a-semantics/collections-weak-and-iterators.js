function test() {
    var r = [];
    var o1 = {}, o2 = {}, o3 = function () {};
    var wm = new WeakMap([[o1, "one"]]);
    wm.set(o2, "two").set(o3, "three");
    r.push(wm.get(o1), wm.get(o2), wm.get(o3), wm.get({}), wm.has(o1), wm.has({}), wm.delete(o1), wm.has(o1), wm.delete(o1), wm.get(o1), wm.set(o1, 1) === wm);
    function E(f) {
        try { return f(); } catch (e) { return e.constructor.name; }
    }
    r.push(E(function () { return wm.set(1, 1); }), E(function () { return wm.set("s", 1); }), E(function () { return wm.set(null, 1); }), E(function () { return new WeakMap([[1, 2]]); }), wm.get(1), wm.has("s"), wm.delete(5), E(function () { return new WeakSet().add(1); }), E(function () { return wm.size; }), E(function () { return WeakMap(); }), E(function () { return new WeakSet([{}]).has({}); }), E(function () { return typeof wm[Symbol.iterator]; }), Object.prototype.toString.call(wm), E(function () { return WeakMap.prototype.get.call(new Map(), {}); }));
    var ws = new WeakSet();
    ws.add(o1).add(o2).add(o1);
    r.push(ws.has(o1), ws.has(o3), ws.delete(o2), ws.has(o2));
    var priv = new WeakMap();
    function Counter() { priv.set(this, { n: 0 }); }
    Counter.prototype.inc = function () { return ++priv.get(this).n; };
    var c1 = new Counter(), c2 = new Counter();
    c1.inc();
    c1.inc();
    c2.inc();
    r.push(c1.inc(), c2.inc(), Object.keys(c1).length);
    var cache = new WeakMap();
    function memo(o) { if (!cache.has(o)) cache.set(o, Object.keys(o).length); return cache.get(o); }
    var objs = [];
    for (var i = 0; i < 50; i++) {
        var o = {};
        for (var j = 0; j < i % 5; j++)
            o["p" + j] = j;
        objs.push(o);
    }
    var total = 0;
    for (var i = 0; i < 50; i++)
        total += memo(objs[i]) + memo(objs[i]);
    r.push(total);
    var m = new Map([["a", 1], ["b", 2]]);
    var mi = m[Symbol.iterator]();
    r.push(Object.prototype.toString.call(mi), mi[Symbol.iterator]() === mi, JSON.stringify(mi.next()), typeof mi.next, Object.getPrototypeOf(Object.getPrototypeOf(mi)) === Object.getPrototypeOf(Object.getPrototypeOf([][Symbol.iterator]())), JSON.stringify([...mi]), JSON.stringify(mi.next()));
    var si = new Set([1]).values();
    r.push(Object.prototype.toString.call(si), JSON.stringify(si.next()), JSON.stringify(si.next()));
    var keysIt = new Map([[1, 2]]).keys(), valsIt = new Map([[1, 2]]).values();
    r.push([...keysIt].join(), [...valsIt].join(), [...new Set([5, 6]).entries()].join(";"), Array.from(new Map([[1, 2]]), function (e) { return e[0] + e[1]; }).join());
    var sparse = [];
    sparse[3] = "x";
    r.push([...sparse.keys()].join(), [...sparse.entries()].join(";"), Array.from(sparse.values()).join(","), Object.prototype.toString.call("s"[Symbol.iterator]()), JSON.stringify([..."ab"].entries().next()));
    return r;
}
var hot = 50;
