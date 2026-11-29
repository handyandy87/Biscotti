var hot = 200;

function test() {
    var s = 0;
    var objs = [{ a: 1, b: 2 }, { a: 3 }, { b: 4, c: { d: 5 } }];
    for (var i = 0; i < 60; i++) {
        var { a = 10, b = 20, c: { d = 30 } = {} } = objs[i % 3];
        var [x, , y = 7, ...zs] = [i, 1, undefined, i, i];
        var [p, q] = "ab";
        [x, y] = [y, x];
        s += a + b + d + x + y + zs.length + p.length + q.length;
    }
    var f = function ({ u, v = 2 }, [w] = [3]) { return u + v + w; };
    return [s, f({ u: 1 }), f({ u: 1, v: 5 }, [9])];
}
