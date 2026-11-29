function test() {
    var r = [];
    var n = Object.create(null);
    n.a = 1;
    n["__proto__"] = 2;
    r.push(Object.keys(n).join(), n.__proto__, typeof n.toString, "a" in n, n.hasOwnProperty, Object.getPrototypeOf(n), Object.prototype.hasOwnProperty.call(n, "a"), String(Object.keys(n)));
    try { String(n); } catch (e) { r.push(e.constructor.name); }
    try { n + ""; } catch (e) { r.push(e.constructor.name); }
    var lit = { __proto__: { inherited: 1 }, own: 2 };
    r.push(lit.inherited, Object.keys(lit).join(), Object.getPrototypeOf(lit).inherited);
    var lit2 = { "__proto__": null };
    var lit3 = { ["__proto__"]: 5 };
    var __proto__ = 7;
    var lit4 = { __proto__ };
    r.push(Object.getPrototypeOf(lit2), Object.keys(lit3).join(), Object.getPrototypeOf(lit3) === Object.prototype, Object.keys(lit4).join(), lit4.__proto__);
    var lit5 = { __proto__: 5 };
    r.push(Object.getPrototypeOf(lit5) === Object.prototype);
    var a = { x: 1 }, b = { y: 2 }, c = { z: 3 };
    Object.setPrototypeOf(a, b);
    Object.setPrototypeOf(b, c);
    r.push(a.x + a.y + a.z, Object.keys(a).join(), "z" in a, a.hasOwnProperty("z"), c.isPrototypeOf(a), a.isPrototypeOf(c), Object.prototype.isPrototypeOf(a));
    try { Object.setPrototypeOf(c, a); } catch (e) { r.push(e.constructor.name); }
    try { c.__proto__ = a; } catch (e) { r.push(e.constructor.name); }
    r.push(Object.setPrototypeOf(1, null), Object.getPrototypeOf(1) === Number.prototype, Object.getPrototypeOf("s") === String.prototype);
    try { Object.setPrototypeOf(undefined, {}); } catch (e) { r.push(e.constructor.name); }
    try { Object.getPrototypeOf(null); } catch (e) { r.push(e.constructor.name); }
    var deep = {};
    var cur = deep;
    for (var i = 0; i < 40; i++)
        cur = Object.setPrototypeOf({ ["l" + i]: i }, cur);
    deep.base = "b";
    r.push(cur.base, cur.l39, cur.l0, Object.keys(cur).join(), "l20" in cur, (function () { var c = 0; for (var k in cur) c++; return c; })());
    var f = function () {};
    f.prototype.m = function () { return "m"; };
    var o = new f();
    r.push(o.m(), o.constructor === f, Object.getPrototypeOf(o) === f.prototype, o instanceof f, o instanceof Object);
    f.prototype = { m2: function () { return "m2"; } };
    var o2 = new f();
    r.push(o2.m2(), o2.constructor === Object, o instanceof f, o2 instanceof f);
    var d = { toString: null, valueOf: null };
    try { d + ""; } catch (e) { r.push(e.constructor.name); }
    var p = { x: 1 };
    var q = Object.create(p, { y: { value: 2, enumerable: true } });
    r.push(JSON.stringify(q), q.x, Object.getPrototypeOf(q) === p, Object.keys(q).join());
    return r;
}
var hot = 50;
