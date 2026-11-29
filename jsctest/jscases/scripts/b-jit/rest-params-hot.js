var hot = 300;

function f(a, ...rest) {
    var t = a;
    for (var i = 0; i < rest.length; i++)
        t += rest[i];
    return [t, rest.length, Array.isArray(rest)];
}

function g(...all) {
    return all.length;
}

function test() {
    var s = 0;
    var out = [];
    for (var i = 0; i < 50; i++) {
        var a = f(i), b = f(i, 1), c = f(i, 1, 2, 3, 4);
        s += a[0] + b[0] + c[0] + a[1] + b[1] * 10 + c[1] * 100 + g() + g(1, 2, 3, 4, 5, 6, 7, 8);
        if (i === 49)
            out.push(a, b, c);
    }
    return [s, out];
}
