function test() {
    var r = [];
    var a = [10, 20, 30];
    var seen = [];
    a.forEach(function (v, i, arr) { seen.push(v + ":" + i + ":" + (arr === a) + ":" + typeof this); }, "ctx");
    r.push(seen.join());
    var mut = [1, 2, 3, 4];
    var visited = [];
    mut.forEach(function (v, i) { visited.push(v); if (i === 0) { mut.push(99); mut[2] = "changed"; } });
    r.push(visited.join(), mut.length);
    var shrink = [1, 2, 3, 4, 5];
    var vs = [];
    shrink.forEach(function (v, i) { vs.push(v); if (i === 1) shrink.length = 3; });
    r.push(vs.join());
    var del = [1, 2, 3, 4];
    var vd = [];
    del.forEach(function (v, i) { vd.push(v); if (i === 0) delete del[2]; });
    r.push(vd.join());
    r.push([1, 2, 3].reduce(function (s, x) { return s + x; }), [1, 2, 3].reduce(function (s, x) { return s + x; }, 10), [[1], [2]].reduce(function (s, x) { return s.concat(x); }, []), [1, 2, 3].reduceRight(function (s, x) { return s + "-" + x; }), [5].reduce(function () { throw 1; }), [].reduce(function () {}, "init"));
    var rargs = [];
    [1, 2, 3].reduce(function (acc, v, i, arr) { rargs.push(acc + ":" + v + ":" + i + ":" + arr.length); return acc + v; }, 100);
    [1, 2].reduceRight(function (acc, v, i) { rargs.push(acc + ":" + v + ":" + i); return acc + v; });
    r.push(rargs.join());
    try { [].reduce(function () {}); } catch (e) { r.push(e.constructor.name); }
    try { [1].map(5); } catch (e) { r.push(e.constructor.name); }
    try { [1].forEach(); } catch (e) { r.push(e.constructor.name); }
    r.push([1, 2, 3].map(function (x) { return x * 2; }), ["1", "2", "3"].map(Number), ["1", "2", "3"].map(parseInt), ["a", "b"].map(function (x, i) { return x + i; }), [1, 2, 3, 4].filter(function (x) { return x % 2; }), [3, 1, 2].filter(Boolean).length, [0, 1, "", "a", null, NaN].filter(Boolean).length);
    r.push([1, 2, 3].some(function (x) { return x > 2; }), [].some(function () { return true; }), [].every(function () { return false; }), [1, 2, 3].every(function (x) { return x > 0; }), [1, 2, 3].find(function (x) { return x > 1; }), [1, 2, 3].findIndex(function (x) { return x > 5; }), [1, 2, 3].findLast(function (x) { return x < 3; }));
    var order = [];
    [3, 1, 2].some(function (x) { order.push(x); return x === 1; });
    [3, 1, 2].every(function (x) { order.push("e" + x); return x > 1; });
    r.push(order.join());
    var thisArr = [];
    [1, 2].map(function () { thisArr.push(this === undefined ? "u" : this === globalThis ? "g" : typeof this); });
    [1].map(function () { "use strict"; thisArr.push(this === undefined ? "u" : "d"); });
    [1].map(function () { thisArr.push(this.v); }, { v: "tv" });
    [1].map(() => { thisArr.push(typeof this); }, { v: 1 });
    r.push(thisArr.join());
    var sparse = [1, , 3];
    var calls = 0;
    sparse.map(function () { calls++; });
    sparse.forEach(function () { calls++; });
    sparse.filter(function () { calls++; return true; });
    sparse.some(function () { calls++; });
    sparse.reduce(function () { calls++; });
    sparse.find(function () { calls++; });
    sparse.findIndex(function () { calls++; });
    r.push(calls);
    var chain = [5, 3, 8, 1, 9, 2].map(function (x) { return x * 2; }).filter(function (x) { return x > 4; }).sort(function (a, b) { return a - b; }).reduce(function (s, x, i) { return s + x * (i + 1); }, 0);
    r.push(chain);
    var lookup = {};
    ["a", "b", "c"].forEach(function (k, i) { lookup[k] = i; });
    r.push(JSON.stringify(lookup), Array.from({ length: 5 }, function (_, i) { return i * i; }).join(), Array.apply(null, Array(3)).map(function (_, i) { return i; }).join());
    var big = [];
    for (var i = 0; i < 200; i++)
        big.push(i);
    r.push(big.map(function (x) { return x * 2; }).filter(function (x) { return x % 3 === 0; }).reduce(function (a, b) { return a + b; }, 0), big.some(function (x) { return x === 199; }), big.every(function (x) { return x < 200; }), big.findLast(function (x) { return x % 7 === 0; }), big.findIndex(function (x) { return x * x > 5000; }));
    return r;
}
var hot = 50;
