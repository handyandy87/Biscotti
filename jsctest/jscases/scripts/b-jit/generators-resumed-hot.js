var hot = 100;

function* gen(n) {
    var t = 0;
    for (var i = 0; i < n; i++) {
        var got = yield i + t;
        t += got === undefined ? 1 : got;
    }
    return t;
}

function* inner() { yield 1; yield 2; return "r"; }
function* outerGen() { var r = yield* inner(); yield r; }

function test() {
    var g = gen(60);
    var s = 0, r = g.next();
    var k = 0;
    while (!r.done) {
        s += r.value;
        r = g.next(k++ % 3);
    }
    var o = [...outerGen()];
    var it = gen(3);
    it.next();
    var ret = it.return(42);
    return [s, r.value, o.join(), ret.value, ret.done, it.next().done];
}
