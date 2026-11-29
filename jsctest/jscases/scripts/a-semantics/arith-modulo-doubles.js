function test() {
    var r = [];
    var vs = [5.5, -5.5, 0.1, 0.3, 1e-7, 123456.789, -0.5, 2 ** 40 + 0.5, 7, -7, 0, -0];
    var ds = [2, -2, 0.25, 0.1, 3, 1e-3, 0.7, 2 ** 31, -(2 ** 31), 1];
    var acc = [];
    for (var i = 0; i < vs.length; i++) {
        var row = 0;
        for (var j = 0; j < ds.length; j++) {
            var m = vs[i] % ds[j];
            row += m * 1000 / 1000;
            if (Object.is(m, -0))
                row += 1000;
        }
        acc.push(row.toPrecision(12));
    }
    r.push(acc.join(" "));
    r.push(5.5 % 2, -5.5 % 2, 0.3 % 0.1, 1 % 0.1, 10 % 3.3, 2 ** 53 % 3, -(2 ** 53) % 3, 1e21 % 7, 4.5 % -1.5, Object.is(-4.5 % 1.5, -0), Object.is(-3 % 3, -0));
    r.push(0.5 % 0.5, 1e-310 % 1e-320, 5e-324 % 5e-324, Object.is(-5e-324 % 5e-324, -0), 1.7976931348623157e308 % 1e308);
    var x = 17.5;
    x %= 5;
    var y = -17;
    y %= 5.5;
    r.push(x, y);
    var s = 0;
    for (var i = 1; i < 120; i++)
        s += (i * 1.5) % (i / 7 + 1);
    r.push(s.toFixed(6));
    return r;
}
var hot = 100;
