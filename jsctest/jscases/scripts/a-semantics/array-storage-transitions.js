function test() {
    var r = [];
    var a = [1, 2, 3];
    a.push(4.5);
    a.push("s");
    a.push({ k: 1 });
    r.push(a.length, a[3], a[4], typeof a[5]);
    var ints = [];
    for (var i = 0; i < 20; i++)
        ints.push(i * 2);
    ints[5] = 0.5;
    ints[6] = -0;
    ints[7] = NaN;
    ints[8] = 2147483648;
    r.push(ints.join(), Object.is(ints[6], -0), ints.indexOf(0.5), ints.indexOf(NaN), ints.includes(NaN));
    var dbl = [0.5, 1.5, 2.5];
    dbl[1] = 7;
    dbl.push(1e300, -Infinity);
    dbl[10] = 1;
    r.push(dbl.length, dbl.slice(0, 6).join(), 7 in dbl, dbl.filter(function () { return true; }).length);
    var holey = [1, 2, 3];
    holey[10] = 11;
    holey.length = 12;
    var filled = 0;
    for (var i = 0; i < holey.length; i++)
        if (holey[i] === undefined)
            filled++;
    r.push(filled, 5 in holey, holey.indexOf(undefined), holey.map(function (x) { return x; }).length);
    for (var i = 0; i < holey.length; i++)
        holey[i] = i;
    r.push(holey.join(), Object.keys(holey).length);
    var q = [];
    for (var i = 0; i < 60; i++)
        q.push(i);
    var shifted = 0;
    for (var i = 0; i < 40; i++)
        shifted += q.shift();
    q.unshift("a", "b");
    r.push(shifted, q.length, q[0], q[2], q.pop(), q.length);
    var big = [];
    big[5000] = 1;
    big[0] = 0;
    r.push(big.length, Object.keys(big).join(), big.indexOf(1));
    var neg = [];
    neg[-1] = "n";
    neg["x"] = "x";
    neg[2 ** 32] = "big";
    neg[0] = 0;
    r.push(neg.length, Object.keys(neg).join(), neg[-1], JSON.stringify(neg));
    var grow = [];
    for (var i = 0; i < 300; i++)
        grow[i] = i % 3 === 0 ? i : i % 3 === 1 ? i + 0.25 : "s" + i;
    r.push(grow.length, grow[0], grow[1], grow[2], grow[299], grow.filter(function (x) { return typeof x === "string"; }).length);
    var f64 = [];
    for (var i = 0; i < 100; i++)
        f64.push(i / 4);
    var sum = 0;
    for (var i = 0; i < f64.length; i++)
        sum += f64[i];
    f64[50] = "x";
    r.push(sum, f64[50], f64[51], f64.reduce(function (s, x) { return typeof x === "number" ? s + x : s; }, 0));
    var arr2 = new Array(5);
    arr2.fill(0.5);
    arr2[2] = 1;
    arr2.length = 3;
    arr2.push(9);
    r.push(arr2.join(), arr2.reverse().join(), arr2.sort().join(), arr2.concat([1.5], [[2]]).length);
    var copy = [];
    for (var i = 0; i < 40; i++)
        copy.push(i);
    var sp = copy.splice(10, 20, "a", "b", "c");
    r.push(sp.length, copy.length, copy[10], copy[12], copy[13]);
    var lens = [0, 1, 2, 3, 7, 8, 9, 15, 16, 17, 31, 32, 33, 64, 100, 1000];
    var ok = lens.map(function (n) { var x = []; for (var i = 0; i < n; i++) x[i] = i; x.length = n >> 1; return x.length + ":" + (x.length ? x[x.length - 1] : "-"); });
    r.push(ok.join());
    return r;
}
var hot = 25;
