function test() {
    var r = [];
    var a = [1, 2, 3, 4, 5, 6];
    r.push(a.at(0), a.at(-1), a.at(6), a.at(-7), a.at(2.9), a.at(NaN), a.at("2"), a.at(), [].at(0));
    r.push(a.findLast(function (x) { return x % 2; }), a.findLastIndex(function (x) { return x % 2; }), a.findLast(function (x) { return x > 10; }), a.findLastIndex(function (x) { return x > 10; }), a.find(function (x) { return x > 2; }), a.findIndex(function (x) { return x > 2; }), [, 1].findLast(function (x) { return x === undefined; }), [, 1].findLastIndex(function (x) { return x === undefined; }));
    var like = { length: 3, 0: "a", 1: "b", 2: "c" };
    r.push(Array.prototype.map.call(like, function (x) { return x + x; }), Array.prototype.join.call(like, "+"), Array.prototype.slice.call(like, 1), Array.prototype.indexOf.call(like, "c"), Array.prototype.reduce.call(like, function (s, x) { return s + x; }), Array.prototype.filter.call("hello", function (c) { return c > "h"; }), Array.prototype.every.call("abc", function (c) { return c >= "a"; }), Array.prototype.at.call(like, -1));
    r.push(Array.prototype.push.call(like, "d"), like.length, like[3], Array.prototype.pop.call(like), like.length, Array.prototype.shift.call(like), like.length, like[0], Array.prototype.unshift.call(like, "z"), like[0], like.length);
    function args() { return Array.prototype.slice.call(arguments, 1).concat(Array.prototype.map.call(arguments, function (x) { return x * 2; })); }
    r.push(args(1, 2, 3), Math.max.apply(null, [1, 5, 3]), Math.min.apply(null, { length: 3, 0: 4, 1: 2, 2: 9 }), String.fromCharCode.apply(null, [72, 105]), Array.apply(null, { length: 3 }).length, Array.apply(null, [3]).length, Function.prototype.call.call(function () { return this; }, 7) == 7);
    r.push((function () { return arguments.length; }).apply(null, { length: 5 }), (function (a, b) { return [a, b]; }).apply(null, "xy".split("")), (function () { return [].slice.call(arguments).reverse(); }).call(null, 1, 2, 3));
    var big = [];
    for (var i = 0; i < 500; i++)
        big.push(i);
    r.push(Math.max.apply(null, big), String.fromCharCode.apply(null, big.slice(65, 70)), (function () { return arguments.length; }).apply(null, big));
    r.push(Array.prototype.lastIndexOf.call("abca", "a"), Array.prototype.some.call({ length: 2, 1: 5 }, function (x) { return x === 5; }), Array.prototype.forEach.call(like, function () {}));
    return r;
}
var hot = 60;
