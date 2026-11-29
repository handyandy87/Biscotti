function test() {
    var r = [];
    var ints = [0, 1, -1, 255, 256, 65535, 2147483647, -2147483648, 4294967295, 2 ** 53, 123456789012, Number.MAX_SAFE_INTEGER, 1e21, 2 ** 64, 255.5, -255.75];
    for (var i = 0; i < ints.length; i++)
        r.push([ints[i].toString(2), ints[i].toString(8), ints[i].toString(16), ints[i].toString(36)].join(" "));
    r.push((0.5).toString(2), (0.1).toString(2), (0.75).toString(16), (0.1).toString(16), (1 / 3).toString(3), (255.255).toString(16), (-0.5).toString(8), (0.5).toString(36));
    r.push((1e21).toString(7), (2 ** 70).toString(2), (2 ** -10).toString(2), (1e-7).toString(16));
    r.push(NaN.toString(2), Infinity.toString(16), (-Infinity).toString(36), (-0).toString(2), (0).toString(36));
    var e = [];
    for (var radix = 2; radix <= 36; radix++)
        e.push((123456789).toString(radix));
    r.push(e.join());
    var bad = [];
    [1, 37, 0, NaN, 2.5, "16", undefined].forEach(function (x) {
        try {
            bad.push((255).toString(x));
        } catch (err) {
            bad.push(err.constructor.name);
        }
    });
    r.push(bad);
    r.push((123n).toString(2), (-255n).toString(16), (2n ** 70n).toString(36));
    return r;
}
var hot = 100;
