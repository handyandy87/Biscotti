var hot = 300;

function C(x) {
    if (!new.target)
        return "plain:" + x;
    this.x = x;
    this.t = new.target === C;
}

class D extends C {
    constructor(x) {
        super(x);
        this.d = new.target === D;
    }
}

function test() {
    var s = 0;
    var first = null;
    for (var i = 0; i < 50; i++) {
        var a = new C(i);
        var b = C(i);
        var c = new D(i);
        var e = Reflect.construct(C, [i], D);
        s += a.x + c.x + e.x + (a.t ? 1 : 0) + (c.t ? 2 : 0) + (c.d ? 4 : 0) + (e.t ? 8 : 0) + b.length;
        if (i === 0)
            first = [b, a.t, c.t, c.d, e.t, e instanceof D];
    }
    return [s, first];
}
