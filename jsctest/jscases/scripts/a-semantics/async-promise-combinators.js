async function test() {
    var out = [];
    var delay = function (v, n) { var p = Promise.resolve(v); for (var i = 0; i < n; i++) p = p.then(function (x) { return x; }); return p; };
    var fail = function (v, n) { var p = Promise.resolve(); for (var i = 0; i < n; i++) p = p.then(function () {}); return p.then(function () { throw v; }); };
    out.push(await Promise.all([delay("a", 3), delay("b", 1), "c", delay("d", 0)]));
    out.push(await Promise.all([]));
    out.push(await Promise.race([delay("slow", 5), delay("fast", 1), delay("mid", 3)]));
    out.push(await Promise.race([delay("x", 2), fail("rej", 0)]).catch(function (e) { return "race-rej:" + e; }));
    out.push(JSON.stringify(await Promise.allSettled([delay(1, 2), fail("no", 1), 3])));
    out.push(await Promise.any([fail("e1", 0), delay("ok", 4), fail("e2", 1)]));
    try { await Promise.any([fail("e1", 1), fail("e2", 0)]); } catch (e) { out.push(e.constructor.name, e.errors.join()); }
    try { await Promise.all([delay(1, 4), fail("first-fail", 1), fail("second-fail", 0)]); } catch (e) { out.push("all-rej:" + e); }
    try { await Promise.any([]); } catch (e) { out.push(e.constructor.name, e.errors.length); }
    var order = [];
    await Promise.all([delay(1, 3).then(function () { order.push("A"); }), delay(2, 1).then(function () { order.push("B"); }), delay(3, 2).then(function () { order.push("C"); }), delay(4, 0).then(function () { order.push("D"); })]);
    out.push(order.join(""));
    order = [];
    await Promise.allSettled([Promise.reject(1).catch(function () { order.push("r"); }), Promise.resolve().then(function () { order.push("s"); })]);
    out.push(order.join(""));
    out.push(await Promise.all([1, 2, 3].map(async function (x) { await null; return x * 2; })));
    out.push(await Promise.all(new Set([Promise.resolve("s1"), "s2"])));
    var results = [];
    for await (var v of [delay("f1", 2), "f2", delay("f3", 0)])
        results.push(v);
    out.push(results.join());
    async function* ag() { yield 1; await null; yield 2; return 3; }
    var agOut = [];
    for await (var v of ag())
        agOut.push(v);
    var it = ag();
    out.push(agOut.join(), JSON.stringify(await it.next()), JSON.stringify(await it.return("early")), JSON.stringify(await it.next()));
    return out;
}
var hot = 60;
