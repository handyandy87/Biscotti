function test() {
    var r = [];
    function l0(a) {
        var b = a + 1;
        return function l1(c) {
            var d = b + c;
            return function l2(e) {
                var f = d * e;
                return function l3(g) {
                    var h = f + g + a;
                    return function l4(i) {
                        var j = h - i + b;
                        return function l5(k) {
                            var l = j + k + c + e;
                            return function l6(m) {
                                a++;
                                b += 2;
                                d += 3;
                                f += 4;
                                h += 5;
                                j += 6;
                                return [a, b, c, d, e, f, g, h, i, j, k, l, m].join();
                            };
                        };
                    };
                };
            };
        };
    }
    var inner = l0(1)(2)(3)(4)(5)(6);
    r.push(inner(7), inner(8));
    var deepest = l0(10)(20)(30)(40)(50)(60);
    r.push(deepest(1), deepest(1), inner(9));
    function mk(depth) {
        var v = depth;
        if (depth === 0)
            return function () { return v; };
        var inner = mk(depth - 1);
        return function () { v += 1; return v + inner(); };
    }
    var m = mk(12);
    r.push(m(), m());
    function chain(n) {
        var fns = [];
        var acc = 0;
        for (var i = 0; i < n; i++) {
            (function (i) {
                var local = i * 2;
                fns.push(function () {
                    return (function () {
                        return (function () {
                            acc += local + i;
                            return acc;
                        })();
                    })();
                });
            })(i);
        }
        return fns;
    }
    var cs = chain(8);
    r.push(cs.map(function (f) { return f(); }), cs[3](), cs[0]());
    var a1 = 1;
    {
        let a2 = 2;
        {
            let a3 = 3;
            {
                let a4 = 4;
                {
                    let a5 = 5;
                    var cl = function () { a1++; a2++; a3++; a4++; a5++; return a1 + a2 * 10 + a3 * 100 + a4 * 1000 + a5 * 10000; };
                }
            }
        }
    }
    r.push(cl(), cl());
    function outer(p1, p2) {
        return (function (q1) {
            return (function (q2) {
                return function () { p1 += q1; q2 += p2; return [p1, p2, q1, q2]; };
            })(q1 * 2);
        })(p1 + p2);
    }
    var o = outer(1, 2);
    r.push(o(), o());
    return r;
}
var hot = 80;
