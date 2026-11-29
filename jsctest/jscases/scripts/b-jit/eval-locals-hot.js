var hot = 200;

function f(n) {
    var x = n;
    var y = 10;
    eval("x = x + y; var z = x * 2;");
    return [x, y, typeof z === "undefined" ? "u" : z];
}

function g(n) {
    "use strict";
    var x = n;
    eval("var x2 = 5; x = x + x2;");
    return [x, typeof x2];
}

function test() {
    var s = 0, last = null;
    for (var i = 0; i < 40; i++) {
        var a = f(i), b = g(i);
        s += a[0] + a[2] + b[0];
        if (i === 39)
            last = [a, b];
    }
    return [s, last];
}
