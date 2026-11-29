function test() {
    var r = [];
    r.push([10, 9, 1, 100, 25, 3, 2].sort(), [3, 1, 2].sort(undefined), ["b", undefined, "a", , "c"].sort(), [undefined, 3, undefined, 1].sort().length, [-1, -2, 10, 1, 0].sort(), [true, false, "true", 1, null, "null"].sort(), [0.5, 0.25, 1e21, 1e-7, 5].sort());
    r.push([5, 1, 4, 2, 3].sort(function (a, b) { return a - b; }), [5, 1, 4, 2, 3].sort(function (a, b) { return b - a; }));
    r.push([0.3, 0.1, 0.2, 0.15].sort(function (a, b) { return a - b; }), [1.5, 1.2, 1.9, 1.1, 1.3].sort(function (a, b) { return (a - b) * 0.001; }), [3, 1, 2].sort(function (a, b) { return a < b ? -0.5 : a > b ? 0.5 : 0; }));
    r.push([3, 1, 2].sort(function (a, b) { return a < b; }).length, [3, 1, 2].sort(function (a, b) { return "x"; }).length, [2, 1].sort(function (a, b) { return NaN; }).length);
    r.push([5, 1, 3].sort(function (a, b) { return a - b > 0 ? 1.9 : -0.1; }), [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12].sort(function (a, b) { return (a % 3) - (b % 3); }));
    r.push(["B", "a", "C"].sort(), ["B", "a", "C"].sort(function (a, b) { var x = a.toLowerCase(), y = b.toLowerCase(); return x < y ? -1 : x > y ? 1 : 0; }));
    r.push([{ toString: function () { return "z"; } }, { toString: function () { return "a"; } }].sort().map(String));
    var a = [3, 2, 1];
    var res = a.sort();
    r.push(res === a, a);
    var big = [];
    var seed = 99;
    for (var i = 0; i < 200; i++) {
        seed = (Math.imul(seed, 69069) + 1) | 0;
        big.push(seed % 1000);
    }
    var b1 = big.slice().sort(), b2 = big.slice().sort(function (x, y) { return x - y; });
    r.push(b1.slice(0, 10).join(), b2.slice(0, 10).join(), b2[199], b1[199]);
    var args = (function () { return Array.prototype.sort.call(arguments, function (x, y) { return y - x; }); })(1, 3, 2);
    r.push(args.length, args[0], args[1], args[2]);
    r.push([, 1, , 0, undefined].sort().length, 0 in [, 1].sort(), Object.keys([3, , 1, , 2].sort()).join());
    return r;
}
var hot = 40;
