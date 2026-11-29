function test() {
    var r = [];
    var order = [];
    class P {
        #a = 1;
        #b = (order.push("b-init"), this.#a + 1);
        static #count = 0;
        static #inc() { return ++P.#count; }
        pub = (order.push("pub-init"), "pub");
        #priv() { return "priv" + this.#a; }
        get #acc() { return this.#a * 10; }
        set #acc(v) { this.#a = v; }
        constructor() { order.push("ctor"); P.#inc(); }
        run() { this.#acc = 7; return [this.#a, this.#b, this.#priv(), this.#acc, P.#count]; }
        static has(o) { return #a in o; }
        static hasMethod(o) { return #priv in o; }
        static read(o) { try { return o.#a; } catch (e) { return e.constructor.name; } }
        static write(o) { try { o.#a = 1; return "ok"; } catch (e) { return e.constructor.name; } }
        static callPriv(o) { try { return o.#priv(); } catch (e) { return e.constructor.name; } }
        static get count() { return P.#count; }
        equals(other) { return this.#a === other.#a; }
    }
    var p = new P(), q = new P();
    r.push(p.run(), P.has(p), P.has({}), P.hasMethod(q), P.read({}), P.write({}), P.callPriv({}), P.count, order.join(), Object.keys(p).join(), JSON.stringify(p), p.equals(q), Object.getOwnPropertyNames(p).join());
    class S {
        static x = 1;
        static y;
        static ["comp" + 1] = 2;
        static #hidden = "h";
        static { S.fromBlock = S.x + 10; S.hid = S.#hidden; }
        static { S.second = S.fromBlock + 1; }
        static m() { return this.x; }
    }
    class T extends S { static x = 5; }
    r.push(S.x, S.y, S.comp1, S.fromBlock, S.hid, S.second, T.m(), T.hasOwnProperty("x"), Object.keys(S).join(), "fromBlock" in T);
    class U {
        a = 1;
        b = this.a + 1;
        ["c" + 1] = 3;
        static order = [];
        d = (U.order.push("d"), 4);
        constructor() { U.order.push("ctor"); }
        method() {}
        arrow = () => this.a;
    }
    class V extends U {
        e = (U.order.push("e"), 5);
        constructor() { U.order.push("V-before"); super(); U.order.push("V-after"); }
    }
    var v = new V();
    r.push(Object.keys(v).join(), U.order.join(), v.arrow.call(null), v.hasOwnProperty("method"), v.b);
    class W { #x = 1; static getX(o) { return o.#x; } }
    class X extends W {}
    r.push(W.getX(new X()), (function () { try { return W.getX(Object.create(new W())); } catch (e) { return e.constructor.name; } })());
    class Y { constructor() { return Proxy.revocable({}, {}).proxy; } }
    class Z extends Y { #tag = "tagged"; static tag(o) { return o.#tag; } }
    r.push(Z.tag(new Z()));
    class Counter {
        static #instances = new Set();
        #id;
        constructor(id) { this.#id = id; Counter.#instances.add(this.#id); }
        static ids() { return [...Counter.#instances].join(); }
    }
    for (var i = 0; i < 5; i++)
        new Counter(i % 3);
    r.push(Counter.ids());
    return r;
}
var hot = 40;
