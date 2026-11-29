function test() {
    var r = [];
    var vs = [0, 1, -1, 123456, 0.00015, 1e21, 1e-7, 5e-324, 1.7976931348623157e308, 12.5, 0.5, 9.5, 99.5, 1.45, 255, 1e100];
    for (var i = 0; i < vs.length; i++)
        r.push([vs[i].toExponential(), vs[i].toExponential(0), vs[i].toExponential(3), vs[i].toExponential(20)].join(" "));
    r.push(NaN.toExponential(2), Infinity.toExponential(), (-Infinity).toExponential(1));
    try { (1).toExponential(101); } catch (e) { r.push(e.constructor.name); }
    r.push(String(1e21), String(1e20), String(123456789012345680000), String(1e-6), String(1e-7), String(1.5e-7), String(0.000001234), String(123e-20), String(1.7976931348623157e308), String(5e-324), String(-1e21), String(1e21 + 1e5));
    r.push(String(999999999999999900000), String(1e21 - 1e5), String(0.0000001), String(10000000000000000000000), String(4.35), String(0.000001), 1e21 + "", 1e-7 + "");
    r.push((25).toString(), (1e300 * 10).toString(), (1 / 3).toString(), (2 / 3).toString(), (100).toString(), (1e5).toString(), 1.0.toString(), (12345.6789e10).toString());
    r.push(JSON.stringify([1e21, 1e-7, 1.5e300, 0.1, -0, 1e20]));
    return r;
}
var hot = 60;
