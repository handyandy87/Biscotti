var hot = 300;

function test() {
    var log = [];
    function side(x) { log.push(x); return x; }
    function f(a, b = a + 1, c = side(b * 2), d = () => a + b + c) {
        a = 100;
        return [b, c, d()];
    }
    var s = 0, last = null;
    for (var i = 0; i < 40; i++) {
        var r = f(i);
        var q = f(i, undefined, 7);
        var w = f(i, null);
        s += r[2] + q[2] + (w[0] === null ? 1 : 0);
        if (i === 39)
            last = [r, q, w];
    }
    return [s, log.length, last];
}
