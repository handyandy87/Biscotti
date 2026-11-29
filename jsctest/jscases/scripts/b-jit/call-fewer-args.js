var hot = 300;

function f(a, b, c) {
    return [a, b, c, arguments.length];
}

function pick(i) {
    switch (i % 4) {
    case 0: return f();
    case 1: return f(1);
    case 2: return f(1, 2);
    default: return f(1, 2, 3);
    }
}

function test() {
    var early = [], late = [];
    var sum = 0;
    for (var i = 0; i < 80; i++) {
        var v = pick(i);
        sum += v[3] * 7 + (v[0] === undefined ? 1 : 0) + (v[2] === undefined ? 2 : 0);
        if (i < 8)
            early.push(v.join("/"));
        if (i >= 72)
            late.push(v.join("/"));
    }
    return [sum, early.join() === late.join(), early.join(";")];
}
