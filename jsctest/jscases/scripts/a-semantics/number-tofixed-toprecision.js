function test() {
    var r = [];
    function E(f) {
        try { return f(); } catch (e) { return e.constructor.name; }
    }
    var vs = [0, -0, 1, -1, 1.005, 1.45, 8.345, 0.5, 1.5, 2.5, 0.000001, 123.456, 1e20, 1e21, 123456789.123456789, -1.5, 0.1, 99.99, 999999.5];
    for (var i = 0; i < vs.length; i++)
        r.push([vs[i].toFixed(0), vs[i].toFixed(2), vs[i].toFixed(10)].join(" "));
    r.push((0.00001).toFixed(3), (1.255).toFixed(2), (10.235).toFixed(2), (0.5).toFixed(0), (1.5).toFixed(0), (2.5).toFixed(0), (-2.5).toFixed(0), (1e-10).toFixed(20), (123.456).toFixed(100).length);
    r.push(E(function () { return (1).toFixed(101); }), E(function () { return (1).toFixed(-1); }), NaN.toFixed(2), Infinity.toFixed(2), (-1e21).toFixed(2));
    var ps = [1, 2, 3, 5, 10, 21];
    var ws = [123.456, 0.000123, 1e21, 1e-7, 99.99, 0.5, 12345678, 1.5, 0];
    for (var i = 0; i < ws.length; i++) {
        var row = [];
        for (var j = 0; j < ps.length; j++)
            row.push(ws[i].toPrecision(ps[j]));
        r.push(row.join(" "));
    }
    r.push(E(function () { return (1).toPrecision(0); }), E(function () { return (1).toPrecision(101); }), (5).toPrecision(), (0.1).toPrecision(21), (1e21).toPrecision(3), (123456).toPrecision(2), (-0).toPrecision(3), NaN.toPrecision(3));
    return r;
}
var hot = 60;
