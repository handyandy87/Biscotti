function test() {
    var r = [];
    function* inner() { var x = yield 1; r.push("in:" + x); try { yield 2; } finally { r.push("inner-finally"); } return "inner-ret"; }
    function* outer() { var res = yield* inner(); r.push("res:" + res); yield 3; return "outer-ret"; }
    var g = outer();
    r.push(JSON.stringify([g.next("ignored"), g.next("a"), g.next("b"), g.next(), g.next()]));
    g = outer();
    g.next();
    g.next();
    r.push(JSON.stringify(g.return("early")), JSON.stringify(g.next()));
    g = outer();
    g.next();
    g.next();
    try { g.throw(new Error("injected")); } catch (e) { r.push("caught:" + e.message); }
    function* catcher() { while (true) { try { yield "waiting"; } catch (e) { yield "got:" + e; } } }
    var c = catcher();
    r.push(c.next().value, c.throw("t1").value, c.next().value, c.throw("t2").value, JSON.stringify(c.return(5)), JSON.stringify(c.next()));
    function* fin() { try { yield 1; yield 2; } finally { yield "cleanup"; r.push("fin-done"); } }
    var f = fin();
    r.push(JSON.stringify([f.next(), f.return("R"), f.next(), f.next()]));
    function* nested() { yield* [1, 2]; yield* "ab"; yield* (function* () { yield "x"; return "ignored"; })(); return yield* (function* () { return "val"; })(); }
    r.push(JSON.stringify(Array.from(nested())), JSON.stringify((function () { var n = nested(), last; for (var i = 0; i < 8; i++) last = n.next(); return last; })()));
    function* take(it, n) { var i = 0; for (var v of it) { if (i++ >= n) return; yield v; } }
    function* nat() { var i = 0; while (true) yield i++; }
    function* map(it, fn) { for (var v of it) yield fn(v); }
    function* filter(it, fn) { for (var v of it) if (fn(v)) yield v; }
    r.push(Array.from(take(filter(map(nat(), function (x) { return x * x; }), function (x) { return x % 2; }), 6)));
    function* fibs() { var a = 0, b = 1; while (true) { yield a; var t = a + b; a = b; b = t; } }
    r.push(Array.from(take(fibs(), 20)).join());
    var gen = nat();
    r.push(gen[Symbol.iterator]() === gen, typeof gen.next, Object.prototype.toString.call(gen), gen.return(1).done, gen.next().done);
    function* running() { try { it.next(); } catch (e) { yield e.constructor.name; } }
    var it = running();
    r.push(it.next().value);
    function* args() { yield arguments.length; yield* arguments; }
    r.push(Array.from(args(7, 8, 9)).join());
    var o = { *g() { yield this.v; }, v: 42 };
    r.push(o.g().next().value);
    class C { *[Symbol.iterator]() { yield "c1"; yield "c2"; } static *s() { yield "st"; } }
    r.push([...new C()].join(), [...C.s()].join());
    function* sendValues() { var a = yield "first"; var b = yield a * 2; return a + b; }
    var s = sendValues();
    r.push(s.next().value, s.next(5).value, JSON.stringify(s.next(10)));
    function* unstarted() { r.push("never"); }
    var u = unstarted();
    r.push(JSON.stringify(u.return("x")), JSON.stringify(u.next()));
    var u2 = unstarted();
    try { u2.throw(new Error("pre")); } catch (e) { r.push(e.message); }
    r.push(JSON.stringify(u2.next()));
    return r;
}
var hot = 50;
