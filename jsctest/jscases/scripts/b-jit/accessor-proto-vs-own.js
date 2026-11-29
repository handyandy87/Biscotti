var hot = 300;

function read(o) {
    return o.v;
}

function test() {
    var proto = {};
    Object.defineProperty(proto, "v", { get: function () { return "p" + this.k; }, configurable: true });
    var o = Object.create(proto);
    o.k = 1;
    var out = [];
    for (var i = 0; i < 70; i++) {
        if (i === 25)
            Object.defineProperty(o, "v", { get: function () { return "own" + this.k; }, configurable: true });
        if (i === 40)
            delete o.v;
        if (i === 55)
            o.v = "data";
        out.push(read(o));
    }
    var seen = [];
    for (var i = 1; i < out.length; i++)
        if (out[i] !== out[i - 1])
            seen.push(i + ":" + out[i]);
    return seen;
}
