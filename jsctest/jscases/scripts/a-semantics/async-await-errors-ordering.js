async function test() {
    var log = [];
    async function thrower() { throw new Error("async-throw"); }
    async function syncThrowAfterAwait() { await null; throw "late"; }
    try { await thrower(); } catch (e) { log.push("c1:" + e.message); }
    try { await syncThrowAfterAwait(); } catch (e) { log.push("c2:" + e); }
    var p = thrower();
    var handled = await p.then(function () { return "no"; }, function (e) { return "rejected:" + e.message; });
    log.push(handled);
    async function tryFinally() {
        try { await null; return "try"; } finally { log.push("fin-ran"); }
    }
    log.push(await tryFinally());
    async function finallyOverride() {
        try { throw new Error("lost"); } catch (e) { await null; return "from-catch"; } finally { await null; log.push("fo-finally"); }
    }
    log.push(await finallyOverride());
    async function loop() {
        var s = 0;
        for (var i = 0; i < 20; i++) {
            try {
                if (i % 5 === 0)
                    await thrower();
                s += i;
            } catch (e) {
                s -= 1;
            }
        }
        return s;
    }
    log.push(await loop());
    var steps = [];
    var a = (async function () { steps.push("a1"); await null; steps.push("a2"); await null; steps.push("a3"); })();
    var b = (async function () { steps.push("b1"); await null; steps.push("b2"); await null; steps.push("b3"); })();
    steps.push("main");
    await Promise.all([a, b]);
    log.push(steps.join(""));
    var viaThen = await Promise.resolve(1).then(function (v) { return v + 1; }).then(function (v) { throw v; }).catch(function (e) { return e * 10; }).finally(function () { return "ignored"; });
    log.push(viaThen);
    var fin = await Promise.reject("r").finally(function () { log.push("f1"); }).catch(function (e) { return "after:" + e; });
    log.push(fin);
    var chain = await Promise.resolve(1).finally(function () { throw "finally-throws"; }).catch(function (e) { return e; });
    log.push(chain);
    var nested = await (async function () { return await (async function () { return await 7; })(); })();
    log.push(nested);
    var arrow = await (async (x, y = 2) => x * y)(21);
    log.push(arrow);
    var obj = { async m() { return this.v; }, v: "method" };
    log.push(await obj.m());
    class K { async am() { return "classAsync"; } static async sm() { return "static"; } }
    log.push(await new K().am(), await K.sm());
    var tv = { then(res, rej) { rej("thenable-rej"); } };
    try { await tv; } catch (e) { log.push(e); }
    var thr = { then() { throw "then-throws"; } };
    try { await thr; } catch (e) { log.push(e); }
    log.push(typeof (async function () {})().then, Object.prototype.toString.call(async function () {}), (async function () {}).constructor.name);
    return log;
}
var hot = 60;
