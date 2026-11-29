function test() {
    var r = [];
    function who() { return this === undefined ? "undef" : this === globalThis ? "global" : typeof this === "object" ? (this === null ? "null" : "obj:" + (this.name || "?")) : typeof this + ":" + String(this); }
    function strictWho() { "use strict"; return this === undefined ? "undef" : this === null ? "null" : typeof this + ":" + String(this); }
    var o = { name: "o", who: who, strictWho: strictWho, nested: { name: "n", who: who } };
    r.push(who(), strictWho(), o.who(), o.nested.who(), (0, o.who)(), (o.who)(), who.call(o), who.call(5), who.call("s"), who.call(null), who.call(undefined), strictWho.call(5), strictWho.call("s"), strictWho.call(null), strictWho.call(undefined), who.apply(o.nested), who.apply({ name: "ap" }, []), who.bind({ name: "b" })(), who.bind({ name: "b" }).call({ name: "ignored" }), strictWho.bind(7)());
    var bound = function (a, b, c) { return [this.v, a, b, c, arguments.length].join(); }.bind({ v: "T" }, 1, 2);
    r.push(bound(3), bound(), bound(3, 4), bound.length, bound.name, new ((function (a) { this.a = a; }).bind(null, 5))().a, typeof bound.prototype);
    var twice = who.bind({ name: "first" }).bind({ name: "second" });
    r.push(twice());
    function Ctor(x) { this.x = x; }
    var BoundCtor = Ctor.bind({ ignored: true }, "pre");
    var inst = new BoundCtor();
    r.push(inst.x, inst instanceof Ctor, inst instanceof BoundCtor, Object.keys(inst).join());
    var arrow = () => this === globalThis;
    var objArrow = { f() { return (() => this.name)(); }, name: "arrow-parent", g: () => typeof this };
    r.push(arrow(), arrow.call({}), objArrow.f(), objArrow.f.call({ name: "rebound" }), objArrow.g());
    function outer() { return [1, 2].map(function () { return this === globalThis; }).concat([1].map(function () { return this.tag; }, { tag: "thisArg" }), [1].map(() => this.tag2)); }
    r.push(outer.call({ tag2: "t2" }));
    var counter = { n: 0, inc() { this.n++; return this; } };
    var inc = counter.inc;
    var sloppyGlobalCall = (function () { try { return inc.call(undefined).n; } catch (e) { return e.constructor.name; } })();
    r.push(counter.inc().inc().n, sloppyGlobalCall);
    r.push(Math.max.apply(null, [1, 5, 2]), Math.max.call(null, 1, 5, 2), Array.prototype.slice.call("abc").join(), Array.prototype.map.call("abc", function (c) { return c.toUpperCase(); }).join(""), [].concat.apply([], [[1], [2]]).join(), Function.prototype.call.call(function () { return this.q; }, { q: "cc" }), Function.prototype.apply.call(Math.min, null, [4, 3]));
    r.push((function () { return arguments.length; }).apply(null, [1, , 3]), (function () { return arguments.length; }).apply(null, { length: 3 }), (function () { return arguments.length; }).apply(null), (function () { return arguments.length; }).apply(null, undefined), (function () { return typeof arguments[1]; }).apply(null, [1, , 3]));
    try { who.apply(null, 5); } catch (e) { r.push(e.constructor.name); }
    try { Function.prototype.call.call(5); } catch (e) { r.push(e.constructor.name); }
    r.push(who.length, ((a, b) => 0).length, (function (a, b = 1, c) {}).length, (function (...a) {}).length, who.name, (function () {}).name, (() => {}).name, ({ m() {} }).m.name, ({ get g() { return 1; } }, Object.getOwnPropertyDescriptor({ get g() { return 1; } }, "g").get.name), (class { static s() {} }).s.name, who.bind().name, new Function("a", "return a").name, (function () {}).bind().name);
    var meth = { ["comp" + 1]: function () {}, sym: Symbol("d") };
    r.push(meth.comp1.name, (function () { var f = function () {}; return f.name; })(), (function () { var g = () => {}; return g.name; })(), (function () { let h; h = function () {}; return h.name; })(), (function () { var obj = {}; obj.p = function () {}; return obj.p.name; })());
    function defaults(a, b = this.d) { return [a, b]; }
    r.push(defaults.call({ d: "dd" }, 1), (function () { return this.constructor === Number; }).call(5), (function () { "use strict"; return typeof this; }).call(5), (function () { return typeof this; }).call(5));
    return r;
}
var hot = 40;
