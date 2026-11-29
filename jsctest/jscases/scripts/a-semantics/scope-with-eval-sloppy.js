function test() {
    var r = [];
    var o = { a: 1, b: 2 };
    with (o) {
        r.push(a + b);
        a = 10;
        var c = 5;
        b++;
    }
    r.push(o.a, o.b, c, o.c);
    var obj = { x: "obj" };
    var x = "local";
    with (obj) {
        r.push(x);
        var f = function () { return x; };
    }
    delete obj.x;
    r.push(f(), x);
    with ({ val: 1 }) {
        var g = function () { return typeof val; };
    }
    r.push(g());
    var proto = { inherited: "p" };
    var withProto = Object.create(proto);
    with (withProto) {
        inherited = "changed";
    }
    r.push(withProto.hasOwnProperty("inherited"), proto.inherited);
    var unscopables = { u: 1, v: 2, [Symbol.unscopables]: { u: true } };
    var u = "outer-u", v = "outer-v";
    with (unscopables)
        r.push(u, v);
    with ([1, 2, 3])
        r.push(length, typeof keys, typeof values);
    with (Math)
        r.push(max(1, 2), floor(PI * 100));
    var counter = { n: 0, inc: function () { return ++this.n; } };
    with (counter) {
        inc();
        inc();
    }
    r.push(counter.n);
    function ev() {
        eval("var injected = 5; function ij() { return injected * 2; }");
        return [injected, ij(), typeof injected];
    }
    r.push(ev());
    function ev2(code) {
        var local = 10;
        return eval(code);
    }
    r.push(ev2("local + 1"), ev2("local = 20; local"), ev2("var local = 30; local"), ev2("typeof arguments"));
    function ev3() {
        var local = 1;
        var indirect = (0, eval)("typeof local");
        var direct = eval("typeof local");
        return [indirect, direct];
    }
    r.push(ev3());
    function ev4() {
        "use strict";
        eval("var strictVar = 1");
        return typeof strictVar;
    }
    r.push(ev4());
    function ev5() {
        var f = eval("(function () { return eval('typeof ev5Local'); })");
        var ev5Local = 1;
        return f();
    }
    r.push(ev5());
    function ev6() {
        for (var i = 0; i < 3; i++)
            eval("var v" + i + " = " + i * 2);
        return [typeof v0, v1, v2, typeof v3];
    }
    r.push(ev6());
    var sum = 0;
    for (var i = 0; i < 30; i++) {
        with ({ i2: i }) {
            sum += i2 + eval("i");
        }
    }
    r.push(sum);
    function ev7(n) {
        var acc = 0;
        for (var i = 0; i < n; i++)
            acc += eval("i * 2");
        return acc;
    }
    r.push(ev7(20));
    r.push(new Function("a", "b", "return a * b + (typeof r)")(3, 4), (new Function("return this"))() === globalThis);
    return r;
}
var hot = 40;
