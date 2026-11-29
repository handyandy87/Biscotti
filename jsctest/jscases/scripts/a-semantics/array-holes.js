function test() {
    var r = [];
    var a = [1, , 3, , 5];
    r.push(a.length, 1 in a, 0 in a, a.hasOwnProperty(3), Object.keys(a), a.join("-"), a.toString(), String([, ]), [, , ].length, [, 1].length);
    var seen = [];
    a.forEach(function (x, i) { seen.push(i + "=" + x); });
    r.push(seen);
    var m = a.map(function (x) { return x * 2; });
    r.push(m, m.length, 1 in m, Object.keys(m).join());
    r.push(a.filter(function () { return true; }), a.some(function (x) { return x === undefined; }), a.every(function (x) { return x > 0; }), a.indexOf(undefined), a.includes(undefined), a.findIndex(function (x) { return x === undefined; }), a.find(function (x, i) { return i === 1; }));
    r.push(a.reduce(function (s, x) { return s + x; }, 0), a.reduceRight(function (s, x) { return s + "," + x; }, ""), JSON.stringify(a), a.concat([, 7]).length, a.slice(1, 4), 1 in a.slice(1, 4), a.flat(), a.entries().next().value);
    var b = [];
    b[5] = 1;
    r.push(b.length, Object.keys(b), b.indexOf(undefined), b.lastIndexOf(undefined));
    var c = Array(4);
    r.push(c.length, 0 in c, c.map(function () { return 1; }).length, Object.keys(c.map(function () { return 1; })).length, Array.apply(null, c).map(function () { return 1; }).join(), [...c].length, Object.keys([...c]).length, Array.from(c).hasOwnProperty(0));
    var d = [1, 2, 3];
    delete d[1];
    r.push(d, 1 in d, d.length, d.sort().length, [3, , 1].sort().concat().join("|"), [, "a"].reverse(), 1 in [, "a"].reverse(), 0 in [, "a"].reverse());
    var e = [1, , 3];
    for (var i = 0, s = 0; i < e.length; i++)
        s += i in e ? e[i] : 100;
    var f = 0;
    for (var k in e)
        f += Number(k);
    r.push(s, f);
    e.length = 2;
    r.push(e, 1 in e);
    var g = [0, 1, 2, 3];
    g.fill(9, 1, 3);
    r.push(g, [, 1].fill(0), 0 in [, 1].fill(0), [1, 2, 3, 4].copyWithin(0, 2), [, 1, , 3].copyWithin(1, 0).hasOwnProperty(2));
    return r;
}
var hot = 60;
