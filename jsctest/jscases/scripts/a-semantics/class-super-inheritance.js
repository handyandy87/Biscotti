function test() {
    var r = [];
    class A {
        constructor(x) { this.x = x; this.kind = "A"; }
        who() { return "A.who"; }
        get g() { return "A.g:" + this.x; }
        static sm() { return "A.sm"; }
        static get sg() { return "A.sg"; }
    }
    class B extends A {
        constructor(x, y) { super(x * 2); this.y = y; this.kind += "B"; }
        who() { return "B>" + super.who(); }
        get g() { return "B>" + super.g; }
        static sm() { return "B>" + super.sm(); }
        arrow() { return (() => super.who())(); }
        setSuper() { super.injected = 5; return [this.injected, Object.hasOwn(this, "injected")]; }
    }
    class C extends B {
        constructor() { super(1, 2); this.kind += "C"; }
        who() { return "C>" + super.who(); }
        static get sg() { return "C>" + super.sg; }
    }
    var c = new C();
    r.push(c.x, c.y, c.kind, c.who(), c.g, C.sm(), C.sg, c.arrow(), c.setSuper(), c instanceof A, Object.getPrototypeOf(C) === B, Object.getPrototypeOf(C.prototype) === B.prototype, C.name, C.length, B.length, typeof C);
    var obj = { __proto__: { hi() { return "proto-hi"; } }, hi() { return "obj>" + super.hi(); } };
    r.push(obj.hi());
    class D extends A { constructor() { var f = () => super(9); f(); this.after = this.x; } }
    r.push(new D().after);
    class E extends A { constructor() { try { this.x; } catch (e) { r.push(e.constructor.name); } super(1); try { super(2); } catch (e) { r.push(e.constructor.name); } } }
    new E();
    class F extends A { constructor() { return { custom: true }; } }
    r.push(new F().custom);
    class G extends A { constructor() { super(1); return 5; } }
    try { new G(); } catch (e) { r.push(e.constructor.name); }
    class H extends A { constructor() { return 5; } }
    try { new H(); } catch (e) { r.push(e.constructor.name); }
    class I extends A { constructor() { } }
    try { new I(); } catch (e) { r.push(e.constructor.name); }
    class J extends null {}
    try { new J(); } catch (e) { r.push(e.constructor.name); }
    try { A(); } catch (e) { r.push(e.constructor.name); }
    try { class K extends 5 {} } catch (e) { r.push(e.constructor.name); }
    class L { static x = 1; static y = L.x + 1; static self = L; z = L.y; }
    r.push(L.y, L.self === L, new L().z);
    var Mixin = function (Base) { return class extends Base { mixed() { return "mixed" + this.x; } }; };
    class N extends Mixin(A) {}
    r.push(new N(3).mixed(), Object.getPrototypeOf(N.prototype).constructor.name === "", N.name);
    var calls = [];
    class O { constructor() { calls.push("O:" + new.target.name); } }
    class P extends O { constructor() { calls.push("P:" + new.target.name); super(); } }
    new P();
    new O();
    r.push(calls.join());
    class Q extends A { who() { return super.who.call({ x: 1 }) + "/" + super["who"](); } }
    r.push(new Q(1).who());
    var desc = Object.getOwnPropertyDescriptor(A.prototype, "who");
    r.push(desc.enumerable, desc.writable, Object.keys(new A(1)).join(), Object.getOwnPropertyNames(A.prototype).join(), Object.getOwnPropertyNames(A).join());
    return r;
}
var hot = 50;
