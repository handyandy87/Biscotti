var hot = 150;

function* count(n) {
    for (var i = 0; i < n; i++)
        yield i;
}

function* tryGen() {
    try {
        yield 1;
        yield 2;
    } finally {
        yield "fin";
    }
}

function test() {
    var s = 0;
    for (var i = 0; i < 30; i++)
        for (var v of count(i % 7))
            s += v;
    var it = tryGen();
    var out = [it.next().value, it.return(9).value, it.next().value, it.next().done];
    var arr = Array.from(count(5), function (x) { return x * x; });
    return [s, out, arr.join()];
}
