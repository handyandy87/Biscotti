var hot = 300;

function f(a, b, c, d) {
    return [this === undefined ? "u" : typeof this, a, b, c, d, arguments.length].join(",");
}

function test() {
    "use strict";
    var b0 = f.bind(undefined);
    var b1 = f.bind(undefined, 1);
    var b2 = f.bind(7, 1, 2);
    var b3 = b2.bind(null, 3);
    var out = [];
    var len = 0;
    for (var i = 0; i < 50; i++) {
        var s = b0(i) + "|" + b1(i, 5) + "|" + b2() + "|" + b3(i) + "|" + b3(i, 9, 9);
        len += s.length;
        if (i === 0 || i === 49)
            out.push(s);
    }
    return [len, out, b2.length, b3.length, b1.name];
}
