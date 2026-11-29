var hot = 300;

function f(a, b) {
    arguments[0] = a + 10;
    b = b + 1;
    return [a, arguments[1], arguments.length, arguments[2]];
}

function g(a) {
    a = 5;
    var r = arguments[0];
    arguments[0] = 6;
    return [r, a];
}

function test() {
    var s = 0, last = null;
    for (var i = 0; i < 50; i++) {
        var r = f(i, 1, 3);
        var q = f(i);
        s += r[0] + r[1] + r[3] + q[0] + (q[1] === undefined ? 100 : 0) + g(i)[0] + g(i)[1] + g()[0];
        if (i === 49)
            last = [r, q, g(), g(1)];
    }
    return [s, last];
}
