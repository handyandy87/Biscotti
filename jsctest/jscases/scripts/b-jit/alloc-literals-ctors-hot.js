var hot = 200;

function P(x, y) { this.x = x; this.y = y; }

class Q {
    a = 1;
    b = this.a + 1;
    static count = 0;
    constructor(c) { this.c = c; Q.count++; }
    sum() { return this.a + this.b + this.c; }
}

function test() {
    Q.count = 0;
    var s = 0;
    for (var i = 0; i < 60; i++) {
        var o = { x: i, y: i * 2, z: [i, { w: i }] };
        var p = new P(i, o.y);
        var q = new Q(i);
        s += o.x + o.z[1].w + p.x + p.y + q.sum();
    }
    return [s, Q.count, Object.keys(new Q(1)).join()];
}
