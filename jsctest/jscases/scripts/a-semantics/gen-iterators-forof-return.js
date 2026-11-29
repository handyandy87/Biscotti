function test() {
    var r = [];
    function mk(log, n) {
        var i = 0;
        return {
            [Symbol.iterator]() { return this; },
            next() { log.push("next" + i); return i < n ? { value: i++, done: false } : { value: undefined, done: true }; },
            return(v) { log.push("return"); return { done: true, value: v }; }
        };
    }
    var log = [];
    for (var x of mk(log, 5)) {
        if (x === 2)
            break;
    }
    r.push(log.join());
    log = [];
    for (var x of mk(log, 5)) {
        if (x === 1)
            continue;
    }
    r.push(log.join());
    log = [];
    try { for (var x of mk(log, 5)) { throw new Error("t"); } } catch (e) { log.push("caught"); }
    r.push(log.join());
    log = [];
    (function () { for (var x of mk(log, 5)) { return x; } })();
    r.push(log.join());
    log = [];
    outer: for (var a of mk(log, 2)) {
        for (var b of mk(log, 3)) {
            if (b === 1)
                continue outer;
        }
    }
    r.push(log.join());
    log = [];
    var [p, q] = mk(log, 5);
    r.push(log.join(), p, q);
    log = [];
    var [h, ...rest] = mk(log, 3);
    r.push(log.join(), h, rest.join());
    log = [];
    var [] = mk(log, 3);
    r.push(log.join());
    log = [];
    Array.from(mk(log, 2));
    new Set(mk(log, 2));
    r.push(log.join());
    log = [];
    try { new Map(mk(log, 2)); } catch (e) { log.push(e.constructor.name); }
    r.push(log.join());
    log = [];
    var bad = { [Symbol.iterator]() { return { next() { return 5; } }; } };
    try { for (var v of bad); } catch (e) { r.push(e.constructor.name); }
    try { for (var v of 5); } catch (e) { r.push(e.constructor.name); }
    try { for (var v of {}); } catch (e) { r.push(e.constructor.name); }
    try { [...undefined]; } catch (e) { r.push(e.constructor.name); }
    var arr = [1, 2, 3];
    var seen = [];
    for (var v of arr) {
        seen.push(v);
        if (v === 1)
            arr.push(4);
    }
    r.push(seen.join());
    var m = new Map([[1, "a"], [2, "b"]]);
    var ms = [];
    for (var [k, val] of m) {
        ms.push(k + val);
        if (k === 1)
            m.set(3, "c");
    }
    r.push(ms.join());
    var str = "a\ud83d\ude00b";
    var chars = [];
    for (var ch of str)
        chars.push(ch.length);
    r.push(chars.join());
    var ai = [10, 20][Symbol.iterator]();
    r.push(JSON.stringify([ai.next(), ai.next(), ai.next(), ai.next()]), typeof ai[Symbol.iterator], Object.prototype.toString.call(ai));
    var ents = [];
    for (var [i, v] of ["x", "y"].entries())
        ents.push(i + v);
    r.push(ents.join(), [...[7, 8].keys()].join(), [..."ab"].join("|"), [...new Set([3, 3, 4])].join(), [...new Map([[1, 2]])].join(";"));
    var spreadLog = [];
    Math.max(...mk(spreadLog, 3));
    r.push(spreadLog.join());
    log = [];
    var iter2 = { [Symbol.iterator]() { return { next() { return { value: 1, done: false }; }, return() { log.push("closed"); return {}; } }; } };
    for (var z of iter2)
        break;
    var [z1, z2] = iter2;
    r.push(log.join(), z1 + z2);
    return r;
}
var hot = 50;
