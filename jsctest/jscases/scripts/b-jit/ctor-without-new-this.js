var hot = 300;

function P(a) {
    this.a = a;
    this.b = this === undefined ? "u" : typeof this;
}

function S(a) {
    "use strict";
    return this === undefined ? "undef" : "other";
}

function test() {
    var r = [];
    var sum = 0;
    for (var i = 0; i < 50; i++) {
        var o = new P(i);
        var s = S(i);
        var t = S.call(null, i);
        var u = S.call(5, i);
        sum += o.a + (s === "undef" ? 1 : 0) + (t === "undef" ? 2 : 0) + (u === "other" ? 4 : 0);
        if (i % 25 === 0)
            r.push(o.b, s, t, u);
    }
    return [sum, r.join()];
}
