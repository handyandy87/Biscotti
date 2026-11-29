var hot = 300;

function read(o) {
    return o.v;
}

function test() {
    var o = {};
    Object.defineProperty(o, "v", { get: function () { return 1; }, configurable: true });
    var out = [];
    for (var i = 0; i < 80; i++) {
        if (i === 30)
            Object.defineProperty(o, "v", { get: function () { return 2; }, configurable: true });
        if (i === 50)
            Object.defineProperty(o, "v", { value: 3, writable: true, configurable: true });
        if (i === 65)
            Object.defineProperty(o, "v", { get: function () { return 4; }, configurable: true });
        out.push(read(o));
    }
    var s = 0;
    for (var i = 0; i < out.length; i++)
        s += out[i] * (i + 1);
    return [s, out[29], out[30], out[50], out[65]];
}
