var hot = 20;

function mul(m, n) {
    return [
        m[0] * n[0] + m[2] * n[1], m[1] * n[0] + m[3] * n[1],
        m[0] * n[2] + m[2] * n[3], m[1] * n[2] + m[3] * n[3],
        m[0] * n[4] + m[2] * n[5] + m[4], m[1] * n[4] + m[3] * n[5] + m[5]
    ];
}
var IDENT = [1, 0, 0, 1, 0, 0];
function translate(x, y) { return [1, 0, 0, 1, x, y]; }
function scale(x, y) { return [x, 0, 0, y, 0, 0]; }
function rot90(k) {
    var c = [1, 0, -1, 0][k & 3], s = [0, 1, 0, -1][k & 3];
    return [c, s, -s, c, 0, 0];
}
function skewX(k) { return [1, 0, k, 1, 0, 0]; }
function det(m) { return m[0] * m[3] - m[1] * m[2]; }
function invert(m) {
    var d = det(m);
    if (d === 0)
        return null;
    return [m[3] / d, -m[1] / d, -m[2] / d, m[0] / d, (m[2] * m[5] - m[3] * m[4]) / d, (m[1] * m[4] - m[0] * m[5]) / d];
}
function apply(m, p) {
    return [m[0] * p[0] + m[2] * p[1] + m[4], m[1] * p[0] + m[3] * p[1] + m[5]];
}
function bbox(m, w, h) {
    var pts = [[0, 0], [w, 0], [w, h], [0, h]].map(function (p) { return apply(m, p); });
    var xs = pts.map(function (p) { return p[0]; }), ys = pts.map(function (p) { return p[1]; });
    return [Math.min.apply(null, xs), Math.min.apply(null, ys), Math.max.apply(null, xs), Math.max.apply(null, ys)];
}

function test() {
    var s = 17;
    function next() {
        s = (Math.imul(s, 1664525) + 1013904223) >>> 0;
        return s >>> 20;
    }
    var r = [];
    var m = IDENT;
    var steps = [translate(10, 20), scale(2, 3), rot90(1), skewX(0.5), translate(-4.25, 8.5), scale(0.5, 0.25), rot90(3)];
    steps.forEach(function (t) { m = mul(m, t); });
    r.push(m.join(","), det(m), invert(m).join(","), mul(m, invert(m)).join(","));
    r.push(bbox(m, 100, 50).join(","));
    var acc = IDENT;
    var h = 0;
    var identCount = 0;
    for (var i = 0; i < 400; i++) {
        var k = next() % 6;
        var t;
        switch (k) {
        case 0: t = translate((next() % 33) - 16, (next() % 33) - 16); break;
        case 1: t = scale(1 + (next() % 3), 1 + (next() % 3)); break;
        case 2: t = rot90(next() % 4); break;
        case 3: t = skewX((next() % 5) - 2); break;
        case 4: t = scale(0.5, 0.5); break;
        default: t = translate(0.25 * (next() % 9), 0);
        }
        acc = mul(acc, t);
        if (Math.abs(acc[0]) > 1e6 || Math.abs(acc[3]) > 1e6 || Math.abs(acc[4]) > 1e9)
            acc = IDENT;
        var p = apply(acc, [next() % 100, next() % 100]);
        h = (Math.imul(h, 33) + (p[0] * 4 | 0) + (p[1] * 4 | 0)) | 0;
        if (acc.join() === IDENT.join())
            identCount++;
    }
    r.push(acc.join(","), h, identCount);
    var inv = invert(scale(4, 8));
    r.push(inv.join(","), invert([1, 2, 2, 4]), Object.is(det(rot90(2)), 1), apply(rot90(1), [3, 4]).join(","), Math.fround(0.1) === 0.1);
    return r;
}
