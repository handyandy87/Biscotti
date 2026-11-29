function test() {
    var r = [];
    var log = [];
    for (var i = 0; i < 6; i++) {
        try {
            if (i % 2)
                throw i;
            log.push("ok" + i);
        } catch (e) {
            log.push("c" + e);
            if (e === 3)
                continue;
        } finally {
            log.push("f" + i);
        }
        log.push("end" + i);
    }
    r.push(log.join());
    function f1() { try { return "try"; } finally { log = ["finally ran"]; } }
    function f2() { try { return "try"; } finally { return "finally"; } }
    function f3() { try { throw new Error("x"); } catch (e) { return "catch"; } finally { return "fin"; } }
    function f4() { for (var i = 0; i < 3; i++) { try { return i; } finally { if (i < 2) continue; } } return "end"; }
    function f5() { do { try { break; } finally { return "from finally"; } } while (true); }
    function f6() { try { try { throw 1; } finally { log.push("inner"); } } catch (e) { return "outer" + e; } }
    function f7() { var x = 1; try { return x; } finally { x = 2; } }
    function f8() { var o = { v: 1 }; try { return o; } finally { o.v = 2; } }
    function f9() { try { throw 1; } catch (e) { throw 2; } finally { return "swallowed"; } }
    function f10() { l: try { return "a"; } finally { break l; } return "b"; }
    r.push(f1(), log.join(), f2(), f3(), f4(), f5(), f6(), f7(), f8().v, f9(), f10());
    var order = [];
    function tracker(name) { order.push(name); return name; }
    try {
        try {
            tracker("t1");
            throw tracker("e1");
        } catch (e) {
            tracker("c1:" + e);
            try {
                throw tracker("e2");
            } finally {
                tracker("f2");
            }
        } finally {
            tracker("f1");
        }
    } catch (e) {
        tracker("c0:" + e);
    } finally {
        tracker("f0");
    }
    r.push(order.join());
    var n = 0;
    for (var i = 0; i < 100; i++) {
        try {
            if (i % 3 === 0)
                throw new Error("e" + i);
            n += i;
        } catch (e) {
            n -= e.message.length;
            continue;
        }
        n++;
    }
    r.push(n);
    var rethrown = (function () {
        try {
            try { throw new TypeError("inner"); } catch (e) { throw e; }
        } catch (e2) { return [e2.constructor.name, e2.message]; }
    })();
    r.push(rethrown);
    var thrownKinds = [1, "s", null, undefined, { a: 1 }, [1], function () {}, Symbol.iterator, 5n, NaN].map(function (v) {
        try { throw v; } catch (e) { return typeof e + (e === v ? "=" : "!"); }
    });
    r.push(thrownKinds.join());
    return r;
}
var hot = 60;
