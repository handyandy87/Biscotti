function test() {
    var r = [];
    function E(f) {
        try { return f(); } catch (e) { return e.constructor.name; }
    }
    r.push(E(function () { x; let x = 1; }), E(function () { var f = function () { return y; }; var v = f(); let y = 2; return v; }), E(function () { let z = z + 1; }), E(function () { const c = 1; c = 2; }), E(function () { typeof undeclaredVar; return typeof undeclaredVar; }), E(function () { return typeof tdz; let tdz; }), E(function () { { let a = 1; } return typeof a; }), E(function () { undeclaredVar2; }), E(function () { class C { static x = C; } return C.x === C; }), E(function () { new D(); class D {} }), E(function () { class F extends F {} }), E(function () { function g(a = b, b) {} g(); }), E(function () { function h(a = a) {} h(); }), E(function () { function k(a, b = a) { return b; } return k(3); }));
    var late = function () { return hoisted(); };
    function hoisted() { return "hoisted"; }
    r.push(late(), typeof hv, typeof hf, (function () { return typeof hv2 + typeof hf2; var hv2 = 1; function hf2() {} })());
    var hv = 1;
    function hf() {}
    var a = 1;
    {
        var a = 2;
    }
    r.push(a);
    let b = 1;
    {
        let b = 2;
        {
            let b = 3;
            r.push(b);
        }
        r.push(b);
    }
    r.push(b);
    var res = [];
    switch (1) {
    case 0:
        let s0 = "never";
    case 1:
        res.push(E(function () { return s0; }));
        break;
    }
    r.push(res);
    for (let i = 0; i < 2; i++) {
        let j = "inner" + i;
        res.push(j);
    }
    r.push(res.join());
    r.push(E(function () { for (let q = q; ;) break; }), E(function () { for (let q of [q]); }), E(function () { try { throw 1; } catch (e) { let e2 = e; return e2; } }));
    const o = { v: 1 };
    o.v = 2;
    r.push(o.v, E(function () { "use strict"; const k = 1; k++; }), E(function () { var t = typeof tdz2; let tdz2; return t; }));
    var fn = function inner() { inner = 5; return typeof inner; };
    r.push(fn());
    var fn2 = function inner2() { "use strict"; try { inner2 = 5; } catch (e) { return e.constructor.name; } };
    r.push(fn2());
    function dup(a, a2) { var a; return a; }
    r.push(dup(7), (function (a) { var a; return a; })(8), (function (a) { var a = 9; return a; })(8), (function () { var a = 1; var a; return a; })());
    return r;
}
var hot = 60;
