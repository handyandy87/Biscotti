var hot = 200;

function t(v) {
    return typeof v;
}

function test() {
    var vals = [1, 1.5, "s", true, undefined, null, {}, [], function () {}, Symbol("q"), 10n, NaN];
    var out = [];
    var s = 0;
    for (var i = 0; i < 100; i++) {
        var v = vals[(i * 5) % vals.length];
        var r = t(v);
        s += r.length * (i % 3 + 1);
        s += typeof v === "number" ? 1 : 0;
        s += typeof v === "object" ? 2 : 0;
        s += typeof v === "function" ? 4 : 0;
        s += typeof v === "undefined" ? 8 : 0;
        if (i < 12)
            out.push(r[0]);
    }
    return [s, out.join(""), typeof undeclaredVarXyz, typeof null];
}
