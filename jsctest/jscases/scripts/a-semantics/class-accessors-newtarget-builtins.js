function test() {
    var r = [];
    class Temp {
        #c = 0;
        static #made = 0;
        get f() { return this.#c * 9 / 5 + 32; }
        set f(v) { this.#c = (v - 32) * 5 / 9; }
        get c() { return this.#c; }
        static get made() { return Temp.#made; }
        constructor() { Temp.#made++; }
    }
    var t = new Temp();
    t.f = 212;
    r.push(t.c, t.f, Temp.made, Object.keys(t).join(), "f" in t, t.hasOwnProperty("f"), typeof Object.getOwnPropertyDescriptor(Temp.prototype, "f").set);
    function F() { return new.target === undefined ? "call" : new.target === F ? "new-F" : "derived"; }
    class G extends F {}
    r.push(F(), new F() instanceof F, Reflect.construct(F, [], G) instanceof G, Reflect.construct(F, []) instanceof F);
    class MyArray extends Array {
        sum() { return this.reduce(function (a, b) { return a + b; }, 0); }
        static get [Symbol.species]() { return Array; }
    }
    var ma = MyArray.from([1, 2, 3]);
    r.push(ma.sum(), ma instanceof MyArray, ma.length, Array.isArray(ma), ma.map(function (x) { return x * 2; }) instanceof MyArray, ma.slice(1) instanceof MyArray, JSON.stringify(ma), ma.concat([4]).constructor === Array);
    ma.push(10);
    ma[7] = 1;
    r.push(ma.length, ma.sum());
    class Stack extends Array {
        peek() { return this[this.length - 1]; }
    }
    var s = new Stack();
    s.push(1, 2, 3);
    r.push(s.peek(), s.length, s.filter(function (x) { return x > 1; }) instanceof Stack, s.filter(function (x) { return x > 1; }).peek(), Stack.of(7, 8).peek(), new Stack(3).length, new Stack(1, 2).length);
    s.length = 1;
    r.push(s.peek(), s.length);
    class MyMap extends Map {
        getOr(k, d) { return this.has(k) ? this.get(k) : d; }
        set(k, v) { return super.set(k, v * 2); }
    }
    var mm = new MyMap([[1, 10], [2, 20]]);
    r.push(mm.get(1), mm.getOr(3, "none"), mm.size, mm instanceof Map, [...mm.keys()].join(), Object.prototype.toString.call(mm));
    class MySet extends Set { add(v) { return super.add(v + 1); } }
    r.push([...new MySet([1, 2])].join());
    class HttpError extends Error {
        constructor(status, msg) { super(msg); this.status = status; }
        get name() { return "HttpError"; }
    }
    var he = new HttpError(404, "nf");
    r.push(String(he), he.status, he instanceof Error, he.message);
    class MyStr extends String { shout() { return this.toUpperCase() + "!"; } }
    r.push(new MyStr("hi").shout(), new MyStr("abc").length, typeof new MyStr("x"), new MyStr("x") + "y");
    class MyNum extends Number { double() { return this * 2; } }
    r.push(new MyNum(21).double(), new MyNum(5) + 1);
    class MyFn extends Function {}
    r.push(typeof new MyFn("return 5"), new MyFn("return 5")());
    class MyP extends Promise {}
    r.push(MyP.resolve(1) instanceof MyP, MyP.resolve(1).then(function () {}) instanceof MyP, Promise.resolve(1) instanceof MyP);
    class MyRe extends RegExp { }
    r.push(new MyRe("a+", "g").test("caat"), new MyRe("b").source, "xbx".replace(new MyRe("b"), "-"));
    class MyU8 extends Uint8Array { first() { return this[0]; } }
    r.push(new MyU8([5, 6]).first(), new MyU8(2).map(function (x) { return x + 1; }) instanceof MyU8, new MyU8([1, 2, 3]).subarray(1).length);
    class MyDate extends Date { year() { return this.getUTCFullYear(); } }
    r.push(new MyDate(Date.UTC(2020, 5, 1)).year());
    var o = { get a() { return 1; }, set a(v) {}, get ["b" + 1]() { return 2; }, set 3(v) {}, get "q r"() { return 4; } };
    r.push(Object.keys(o).join(), o.a, o.b1, o["q r"], o[3]);
    return r;
}
var hot = 40;
