var hot = 100;

function build(d) {
    return d === 0 ? { v: 1, l: null, r: null } : { v: d, l: build(d - 1), r: build(d - 1) };
}

function walk(t) {
    return t === null ? 0 : t.v + walk(t.l) + walk(t.r);
}

function height(t) {
    return t === null ? 0 : 1 + Math.max(height(t.l), height(t.r));
}

function test() {
    var t = build(9);
    return [walk(t), height(t), walk(build(3))];
}
