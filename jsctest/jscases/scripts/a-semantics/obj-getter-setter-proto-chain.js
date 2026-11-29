function test() {
    var r = [];
    var log = [];
    var base = {
        _v: 1,
        get v() { log.push("get-base"); return this._v; },
        set v(x) { log.push("set-base"); this._v = x; }
    };
    var mid = Object.create(base);
    var leaf = Object.create(mid);
    r.push(leaf.v, Object.keys(leaf).length);
    leaf.v = 5;
    r.push(leaf._v, base._v, Object.keys(leaf).join(), leaf.v, base.v);
    Object.defineProperty(mid, "v", { get: function () { log.push("get-mid"); return 100; }, configurable: true });
    r.push(leaf.v, base.v);
    leaf.v = 7;
    r.push(leaf._v, Object.getOwnPropertyDescriptor(leaf, "v") === undefined);
    "use strict";
    var strictSet = (function () { "use strict"; try { leaf.v = 9; return "ok"; } catch (e) { return e.constructor.name; } })();
    r.push(strictSet);
    var ro = Object.create(Object.defineProperty({}, "k", { value: 1, writable: false }));
    ro.k = 2;
    var roStrict = (function () { "use strict"; try { ro.k = 3; return "ok"; } catch (e) { return e.constructor.name; } })();
    r.push(ro.k, roStrict, Object.keys(ro).length);
    Object.defineProperty(ro, "k", { value: 4, enumerable: true });
    r.push(ro.k, Object.keys(ro).join());
    var counter = { n: 0, get next() { return ++this.n; } };
    var c2 = Object.create(counter);
    r.push(counter.next, c2.next, c2.next, counter.n, c2.n);
    var acc = {
        get a() { return { get b() { return 42; } }; }
    };
    r.push(acc.a.b);
    var lazy = {
        get x() { Object.defineProperty(this, "x", { value: "computed", writable: false, enumerable: true }); return "first"; }
    };
    r.push(lazy.x, lazy.x, Object.getOwnPropertyDescriptor(lazy, "x").writable);
    class T {
        static get s() { return "static" + this.name; }
        get g() { return "g"; }
        set g(v) { log.push("T.g=" + v); }
    }
    class U extends T {}
    var u = new U();
    u.g = 3;
    r.push(U.s, u.g, Object.keys(u).length, Object.getOwnPropertyNames(T.prototype).join());
    var sup = { get who() { return "sup"; } };
    var sub = { __proto__: sup, get who() { return "sub>" + super.who; } };
    r.push(sub.who);
    var o = { get [("dyn" + 1)]() { return 1; }, set ["dyn" + 1](v) {} };
    var d = Object.getOwnPropertyDescriptor(o, "dyn1");
    r.push(typeof d.get, typeof d.set, d.enumerable, d.configurable);
    var onlyGet = { get z() { return 1; } };
    onlyGet.z = 5;
    var errOnly = (function () { "use strict"; try { onlyGet.z = 5; return "ok"; } catch (e) { return e.constructor.name; } })();
    r.push(onlyGet.z, errOnly);
    var thisProbe = { get me() { return this; } };
    r.push(thisProbe.me === thisProbe, Object.create(thisProbe).me === thisProbe, (function () { return Object.getOwnPropertyDescriptor(thisProbe, "me").get.call(5) === 5; })(), (function () { "use strict"; return Object.getOwnPropertyDescriptor(thisProbe, "me").get.call(5) === 5; })());
    r.push(log.join());
    return r;
}
var hot = 50;
