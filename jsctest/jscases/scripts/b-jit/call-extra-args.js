var hot = 300;

function f(a) {
    var t = a;
    for (var i = 1; i < arguments.length; i++)
        t += arguments[i];
    return t + arguments.length * 1000;
}

function test() {
    var out = [];
    var acc = 0;
    for (var i = 0; i < 60; i++) {
        var v;
        switch (i % 3) {
        case 0: v = f(i); break;
        case 1: v = f(i, 1, 2); break;
        default: v = f(i, 1, 2, 3, 4, 5, 6, 7);
        }
        acc += v;
        if (i < 6 || i >= 54)
            out.push(v);
    }
    return [acc, out.slice(0, 6).join() === out.slice(6).join(), out.slice(0, 6).join()];
}
