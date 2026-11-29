function test() {
    var items = [];
    var seed = 12345;
    for (var i = 0; i < 120; i++) {
        seed = (Math.imul(seed, 1103515245) + 12345) & 0x7fffffff;
        items.push({ k: seed % 6, id: i });
    }
    var sorted = items.slice().sort(function (a, b) { return a.k - b.k; });
    var stable = true;
    for (var i = 1; i < sorted.length; i++)
        if (sorted[i - 1].k === sorted[i].k && sorted[i - 1].id > sorted[i].id)
            stable = false;
    var desc = items.slice().sort(function (a, b) { return b.k - a.k; });
    var stable2 = true;
    for (var i = 1; i < desc.length; i++)
        if (desc[i - 1].k === desc[i].k && desc[i - 1].id > desc[i].id)
            stable2 = false;
    var bools = items.slice(0, 30).sort(function (a, b) { return (a.k > 2) - (b.k > 2); });
    var r = [stable, stable2, sorted.slice(0, 8).map(function (x) { return x.k + ":" + x.id; }).join(), desc.slice(0, 8).map(function (x) { return x.k + ":" + x.id; }).join()];
    r.push(bools.map(function (x) { return x.id; }).join());
    var objs = [{ n: "b", v: 1 }, { n: "a", v: 1 }, { n: "c", v: 0 }, { n: "d", v: 1 }, { n: "e", v: 0 }];
    r.push(objs.sort(function (a, b) { return a.v - b.v; }).map(function (x) { return x.n; }).join(""));
    var strs = ["b1", "a2", "b0", "a1", "c9", "a0"];
    r.push(strs.sort(function (a, b) { return a[0] < b[0] ? -1 : a[0] > b[0] ? 1 : 0; }).join());
    return r;
}
var hot = 50;
