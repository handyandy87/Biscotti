function test() {
    var r = [];
    function cw(args) { return Array.prototype.copyWithin.apply([0, 1, 2, 3, 4, 5, 6, 7], args).join(""); }
    r.push(cw([0, 3]), cw([3, 0]), cw([1, 0, 4]), cw([-2, 0]), cw([0, -3]), cw([2, 1, 6]), cw([0, 4, 2]), cw([0, 0]), cw([7, 0]), cw([100, 0]), cw([0, 100]), cw([-100, 2]), cw([1, 2, -1]), cw([NaN, 2]), cw([1]));
    function fl(args, len) { return Array.prototype.fill.apply(new Array(len || 5).fill(0), args).join(""); }
    r.push(fl([1]), fl([1, 2]), fl([1, 2, 4]), fl([1, -2]), fl([1, -3, -1]), fl([7, 4, 1]), fl([7, 10]), fl([7, -10, 2]), fl(["s", 1.9, 3.9]), fl([]), fl([1, NaN, NaN]));
    var shared = [];
    var filled = new Array(3).fill(shared);
    filled[0].push(1);
    r.push(filled.map(function (x) { return x.length; }), Array.from({ length: 3 }, function (_, i) { return i * i; }));
    r.push([1, [2, [3, [4, [5]]]]].flat(), [1, [2, [3, [4, [5]]]]].flat(2), [1, [2, [3, [4, [5]]]]].flat(Infinity), [1, [2]].flat(0), [1, [2]].flat(-1), [[1], , [2]].flat(), [[], [[]]].flat(), [[[]]].flat(2).length);
    r.push([1, 2, 3].flatMap(function (x) { return [x, x * 2]; }), [1, 2].flatMap(function (x) { return [[x]]; }), ["a b", "c"].flatMap(function (s) { return s.split(" "); }), [1, 2, 3].flatMap(function (x, i, arr) { return x % 2 ? [] : [i, arr.length]; }), [3].flatMap(function (x) { return x; }));
    var o = { length: 2, 0: [1], 1: [2] };
    r.push(Array.prototype.flat.call(o), Array.prototype.flatMap.call(o, function (x) { return x; }));
    var nested = [];
    var cur = nested;
    for (var i = 0; i < 30; i++) {
        var nx = [i];
        cur.push(nx);
        cur = nx;
    }
    r.push(nested.flat(Infinity).join(), nested.flat(5).length);
    return r;
}
var hot = 60;
