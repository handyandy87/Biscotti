var hot = 300;

function f(a, b, c) {
    var n = arguments.length;
    var rest = [];
    for (var i = 3; i < n; i++)
        rest.push(arguments[i]);
    return n * 100 + rest.length * 10 + (c === undefined ? 1 : 0) + rest.reduce(function (x, y) { return x + y; }, 0);
}

function test() {
    var s = 0;
    var r = [];
    for (var i = 0; i < 60; i++) {
        var v;
        switch (i % 5) {
        case 0: v = f(); break;
        case 1: v = f(1, 2); break;
        case 2: v = f(1, 2, 3); break;
        case 3: v = f(1, 2, 3, 4); break;
        default: v = f(1, 2, 3, 4, 5, 6);
        }
        s += v;
        if (i < 5)
            r.push(v);
    }
    return [s, r.join()];
}
