function test() {
    var r = [];
    function E(f) {
        try { return f(); } catch (e) { return e.constructor.name; }
    }
    var frozen = Object.freeze({ a: 1 });
    r.push(E(function () { return new Proxy(frozen, { get: function () { return 2; } }).a; }), E(function () { return new Proxy(frozen, { has: function () { return false; } }).hasOwnProperty; }), E(function () { return "a" in new Proxy(frozen, { has: function () { return false; } }); }), E(function () { return delete new Proxy(frozen, { deleteProperty: function () { return true; } }).a; }), E(function () { return Object.keys(new Proxy(frozen, { ownKeys: function () { return []; } })); }), E(function () { return Object.keys(new Proxy({}, { ownKeys: function () { return ["a", "a"]; } })); }), E(function () { return Object.keys(new Proxy({}, { ownKeys: function () { return [1]; } })); }), E(function () { return Object.getPrototypeOf(new Proxy(frozen, { getPrototypeOf: function () { return null; } })); }), E(function () { return Object.isExtensible(new Proxy({}, { isExtensible: function () { return false; } })); }), E(function () { return Object.preventExtensions(new Proxy({}, { preventExtensions: function () { return true; } })); }), E(function () { return Object.getOwnPropertyDescriptor(new Proxy({}, { getOwnPropertyDescriptor: function () { return { value: 1, configurable: false }; } }), "x"); }), E(function () { return Object.defineProperty(new Proxy({}, { defineProperty: function () { return false; } }), "x", {}); }));
    r.push(E(function () { "use strict"; new Proxy({}, { set: function () { return false; } }).x = 1; return "no-throw"; }), E(function () { new Proxy({}, { set: function () { return false; } }).x = 1; return "sloppy-ok"; }), E(function () { return Reflect.set(new Proxy({}, { set: function () { return false; } }), "x", 1); }), E(function () { "use strict"; return delete new Proxy({}, { deleteProperty: function () { return false; } }).x; }));
    var rv = Proxy.revocable({ a: 1 }, {});
    r.push(rv.proxy.a);
    rv.revoke();
    r.push(E(function () { return rv.proxy.a; }), E(function () { return "a" in rv.proxy; }), E(function () { return Object.keys(rv.proxy); }), E(function () { return typeof rv.proxy; }), E(function () { return Array.isArray(rv.proxy); }), E(function () { return typeof new Proxy(rv.proxy, {}); }), E(function () { rv.revoke(); return "again-ok"; }), E(function () { return new Proxy(1, {}); }), E(function () { return new Proxy({}, 1); }), E(function () { return Proxy({}, {}); }), typeof Proxy.prototype);
    var fr = Proxy.revocable(function () {}, {});
    fr.revoke();
    r.push(typeof fr.proxy, E(function () { return fr.proxy(); }));
    r.push(Reflect.ownKeys({ b: 1, 2: 1, a: 1, 1: 1, [Symbol.for("s")]: 1 }).map(String).join(), Reflect.ownKeys([1, 2]).join(), Reflect.has({ a: 1 }, "a"), Reflect.get({ get x() { return this.y; } }, "x", { y: "receiver" }), Reflect.set({ set x(v) { this.got = v; } }, "x", 5, Object.assign({}, { rcv: 1 })), Reflect.getPrototypeOf([]) === Array.prototype, Reflect.setPrototypeOf({}, null), Reflect.setPrototypeOf(Object.freeze({}), {}), Reflect.defineProperty(Object.freeze({}), "x", { value: 1 }), Reflect.deleteProperty(Object.freeze({ a: 1 }), "a"), Reflect.isExtensible(Object.freeze({})), Reflect.preventExtensions({}), Reflect.apply(Math.max, null, [1, 3, 2]), Reflect.construct(Date, [2020, 0, 1]).getFullYear(), Reflect.getOwnPropertyDescriptor({ a: 1 }, "a").value);
    var recv = {};
    Reflect.set({ set x(v) { this.got = v; } }, "x", 5, recv);
    r.push(recv.got, E(function () { return Reflect.get(1, "a"); }), E(function () { return Reflect.ownKeys(1); }), E(function () { return Reflect.construct(function () {}, 1); }), E(function () { return Reflect.construct(() => {}, []); }), E(function () { return Reflect.apply(1); }), Object.prototype.toString.call(Reflect), Reflect.has([], "length"));
    var inherit = Object.create(new Proxy({}, { get: function (t, k, rc) { return "via-proto:" + String(k) + ":" + (rc === inherit); }, has: function (t, k) { return k === "magic"; } }));
    r.push(inherit.foo, "magic" in inherit, "other" in inherit, inherit.hasOwnProperty === undefined ? "no-hop" : typeof inherit.hasOwnProperty);
    var counter = 0;
    var logger = new Proxy({}, { get: function (t, k) { counter++; return k === "then" ? undefined : function () { return k; }; } });
    r.push(logger.anything(), logger.other(), counter);
    var dflt = new Proxy({}, { get: function (t, k) { return k in t ? t[k] : "default-" + String(k); } });
    dflt.set = 1;
    r.push(dflt.set, dflt.unset);
    var neg = new Proxy([10, 20, 30], { get: function (t, k, rc) { var i = Number(k); return Number.isInteger(i) && i < 0 ? t[t.length + i] : Reflect.get(t, k, rc); } });
    r.push(neg[-1], neg[0], neg.length, neg.slice(1).join());
    return r;
}
var hot = 30;
