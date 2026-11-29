function test() {
    var r = [];
    var hard = [0.1, 0.2, 0.3, 0.1 + 0.2, 1 / 3, 2 / 3, 5e-324, 1.7976931348623157e308, 2 ** 0.5, 4.35, 0.000001, 123456789.12345679, 9007199254740993, 1.0000000000000002, 0.30000000000000004, 8.41e21, 5e-7, 1.2345678901234567e-5, 100, 1e23, 8.5e-8, 6.02214076e23, 2.2250738585072014e-308, 4.9e-324, 1.5e-323, 123456.7890123456, 0.9999999999999999, 9.999999999999999e22];
    var s = [];
    for (var i = 0; i < hard.length; i++) {
        var t = String(hard[i]);
        s.push(t);
        if (Number(t) !== hard[i])
            s.push("BAD" + i);
    }
    r.push(s.join(" "));
    var x = 0x12345678;
    var bad = 0;
    var out = [];
    for (var i = 0; i < 300; i++) {
        x = (Math.imul(x, 1103515245) + 12345) | 0;
        var d = (x >>> 0) / 4294967296 * (10 ** ((i % 30) - 10));
        var t = String(d);
        if (Number(t) !== d)
            bad++;
        if (i % 25 === 0)
            out.push(t);
    }
    r.push(bad, out.join(" "));
    var y = 0.1;
    for (var i = 0; i < 40; i++)
        y = y * 1.7 + 0.01;
    r.push(y, String(y), y.toString(16).length > 5);
    return r;
}
var hot = 50;
