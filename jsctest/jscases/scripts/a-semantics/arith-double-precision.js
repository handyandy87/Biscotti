function test() {
    var r = [];
    r.push(0.1 + 0.2, 0.1 + 0.2 === 0.3, 0.1 * 3, 0.7 + 0.1, 0.57 * 100, 1.1 * 1.1, 9.95 * 100, 4.35 * 100, 1.005 * 1000, 1 / 3, 2 / 3, 10 / 3);
    r.push(2 ** 53 + 1, 2 ** 53 + 2, 2 ** 53 - 1, Number.MAX_SAFE_INTEGER + 2, Number.MAX_SAFE_INTEGER + 1 === Number.MAX_SAFE_INTEGER + 2, Number.MIN_SAFE_INTEGER - 1);
    r.push(Number.EPSILON, 1 + Number.EPSILON === 1, 1 + Number.EPSILON / 2 === 1, 1 + Number.EPSILON > 1, Number.EPSILON * 2 ** 52);
    r.push(Number.MIN_VALUE, Number.MIN_VALUE / 2, Number.MIN_VALUE * 2, Number.MIN_VALUE * 0.5 === 0, Number.MAX_VALUE, 2.2250738585072014e-308, 2.2250738585072014e-308 / 2, 2.225073858507201e-308);
    r.push(5e-324 * 3, 1e-323 / 2, 4.9406564584124654e-324, 1e-310 * 1e10, 1e-310 + 1e-310, 1e308 + 1e308, 1e308 * 10 / 10, 1e-320 * 1e-10);
    r.push(Number.isInteger(2 ** 53), Number.isSafeInteger(2 ** 53), Number.isSafeInteger(2 ** 53 - 1), Number.isInteger(5.0000000000000001), Number.isInteger(1e300), Number.isInteger(-0));
    var s = 0;
    for (var i = 0; i < 1000; i++)
        s += 0.1;
    r.push(s, s.toFixed(10));
    var big = 1;
    for (var i = 0; i < 60; i++)
        big = big * 2 + 1;
    r.push(big, big - 1 === big, (2 ** 60 + 1) % 2);
    var h = 0;
    for (var i = 1; i < 60; i++)
        h += 1 / i;
    r.push(h, Math.fround(h), h * 1e16 % 1000);
    r.push(9007199254740993, 9007199254740995, 0.1 + 0.7, 3 * 1.1, 1e23, 1.7976931348623157e308 + 1e292, 123456789 * 987654321);
    return r;
}
var hot = 100;
