function test() {
    var r = [];
    function F() {}
    var f = new F();
    class A {}
    class B extends A {}
    var b = new B();
    r.push(f instanceof F, f instanceof Object, {} instanceof F, b instanceof A, b instanceof B, new A() instanceof B, [] instanceof Array, [] instanceof Object, (function () {}) instanceof Function, Function instanceof Object, Object instanceof Function, 5 instanceof Number, new Number(5) instanceof Number, "s" instanceof String, null instanceof Object);
    var Even = { [Symbol.hasInstance]: function (n) { return n % 2 === 0; } };
    r.push(2 instanceof Even, 3 instanceof Even, "4" instanceof Even);
    class Odd {
        static [Symbol.hasInstance](n) { return n % 2 === 1; }
    }
    r.push(1 instanceof Odd, 2 instanceof Odd, new Odd() instanceof Odd);
    r.push(Function.prototype[Symbol.hasInstance].call(F, f), Function.prototype[Symbol.hasInstance].call(F, 5));
    try { f instanceof {}; } catch (e) { r.push(e.constructor.name); }
    try { f instanceof 5; } catch (e) { r.push(e.constructor.name); }
    try { f instanceof (() => {}); } catch (e) { r.push(e.constructor.name); }
    var bound = F.bind(null);
    r.push(f instanceof bound, new bound() instanceof F, new bound() instanceof bound);
    function G() {}
    G.prototype = F.prototype;
    r.push(f instanceof G);
    var fake = Object.create(F.prototype);
    r.push(fake instanceof F, Object.getPrototypeOf(fake) === F.prototype);
    function H() {}
    H.prototype = 5;
    try { ({}) instanceof H; } catch (e) { r.push(e.constructor.name); }
    var proxyF = new Proxy(F, {});
    r.push(f instanceof proxyF);
    var calls = [];
    var tracked = { [Symbol.hasInstance](v) { calls.push(typeof v); return !!v; } };
    r.push(0 instanceof tracked, "x" instanceof tracked, calls.join());
    r.push(typeof f.constructor, f.constructor === F, Object.prototype.toString.call(f), Object.prototype.toString.call([]), Object.prototype.toString.call(null), Object.prototype.toString.call(function () {}), Object.prototype.toString.call(1), Object.prototype.toString.call(new Date(0)), Object.prototype.toString.call(/x/), Object.prototype.toString.call(Symbol()), Object.prototype.toString.call(1n), Object.prototype.toString.call(new Error()), Object.prototype.toString.call(function* () {}()), Object.prototype.toString.call(Promise.resolve()), Object.prototype.toString.call(new Map()), Object.prototype.toString.call(JSON), Object.prototype.toString.call(Math));
    return r;
}
var hot = 50;
