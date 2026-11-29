var hot = 300;

function f(a, b) {
    "use strict";
    arguments[0] = a + 10;
    b = b + 1;
    return [a, arguments[0], arguments[1], arguments.length];
}

function h(a = 1, b) {
    arguments[0] = 99;
    return [a, arguments.length];
}

function test() {
    var s = 0, last = null;
    for (var i = 0; i < 50; i++) {
        var r = f(i, 2);
        var q = h(i);
        s += r[0] + r[1] + r[2] + r[3] + q[0] + q[1];
        if (i === 49)
            last = [r, q, h(), f()];
    }
    return [s, last];
}
