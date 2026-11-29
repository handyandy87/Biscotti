var hot = 20;

function test() {
    var o = { a: 0, b: 1, c: 2 };
    for (var i = 0; i < 20000; i++) {
        o.a += o.b;
        o.b = (o.b + o.c) % 1000;
        o.c = i & 3;
    }
    var p = { n: 0 };
    for (var i = 0; i < 10000; i++) {
        if (i === 5000)
            p.extra = 1;
        p.n += i;
    }
    return [o.a, o.b, o.c, p.n, p.extra];
}
