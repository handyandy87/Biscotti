var hot = 300;

function test() {
    var vals = [0, 1.9, -1.9, 2147483648, 4294967295, 4294967296, 1e20, -1e20, NaN, Infinity, 0.5, -0, 2147483647.5, 123456789012];
    var out = [];
    var s = 0;
    for (var i = 0; i < 70; i++) {
        var v = vals[i % vals.length];
        var r = (v | 0) + (v >> 1) + (v >>> 3) + (v & 255) + (v ^ 5) + (~v) + (v << 3);
        s += r;
        if (i < vals.length)
            out.push(v | 0, v >>> 0);
    }
    return [s, out.join()];
}
