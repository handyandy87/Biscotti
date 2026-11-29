function test() {
    var r = [];
    function fib(n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }
    var fact = function f(n) { return n <= 1 ? 1 : n * f(n - 1); };
    r.push(fib(15), fact(10), fact(20));
    function depth(n) { return n === 0 ? 0 : 1 + depth(n - 1); }
    r.push(depth(1000), depth(5000));
    var isEven, isOdd;
    isEven = function (n) { return n === 0 ? true : isOdd(n - 1); };
    isOdd = function (n) { return n === 0 ? false : isEven(n - 1); };
    r.push(isEven(100), isOdd(101), isEven(7));
    function acc(n, total) { return n === 0 ? total : acc(n - 1, total + n); }
    r.push(acc(2000, 0));
    var memo = {};
    function m(n) { return n in memo ? memo[n] : (memo[n] = n < 2 ? n : m(n - 1) + m(n - 2)); }
    r.push(m(60), Object.keys(memo).length);
    function hanoi(n, a, b, c) { return n === 0 ? 0 : hanoi(n - 1, a, c, b) + 1 + hanoi(n - 1, c, b, a); }
    r.push(hanoi(10, "a", "b", "c"));
    function ack(m, n) { return m === 0 ? n + 1 : n === 0 ? ack(m - 1, 1) : ack(m - 1, ack(m, n - 1)); }
    r.push(ack(2, 3));
    var curry = function (a) { return function (b) { return function (c) { return a + b * c; }; }; };
    r.push(curry(1)(2)(3));
    function compose() {
        var fns = arguments;
        return function (x) {
            for (var i = fns.length - 1; i >= 0; i--)
                x = fns[i](x);
            return x;
        };
    }
    r.push(compose(function (x) { return x + 1; }, function (x) { return x * 2; }, Math.abs)(-5));
    var y = function (f) { return (function (x) { return x(x); })(function (x) { return f(function (v) { return x(x)(v); }); }); };
    r.push(y(function (self) { return function (n) { return n < 2 ? 1 : n * self(n - 1); }; })(8));
    r.push(typeof fib.name, fib.name, fact.name, fib.length, (function (a, b) {}).length, ((a, b = 1, c) => 0).length, (function (...x) {}).length);
    function tco(n) { return n === 0 ? "done" : tco(n - 1); }
    r.push(tco(3000));
    var o = { m: function () { return this === o; }, a: () => typeof this };
    var detached = o.m;
    r.push(o.m(), detached(), detached.call(o), (0, o.m)(), o.m.bind(null)(), typeof o.a());
    function ctor() { if (!new.target) return "call"; this.made = true; }
    r.push(ctor(), new ctor().made, Reflect.construct(ctor, []).made);
    return r;
}
var hot = 30;
