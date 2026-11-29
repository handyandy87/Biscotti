function test() {
    var r = [];
    var vals = [0, -0, 0.5, -0.5, 1.5, -1.5, 2.5, -2.5, 0.49999999999999994, -0.49999999999999994, 4503599627370495.5, 4503599627370497, -4503599627370495.5, 1e21, -1e21, 1e-300, NaN, Infinity, -Infinity, 123.456, -123.456, 2147483647.5, -2147483648.5, 9007199254740991, 0.1, 99.9999, 5e-324];
    function s(x) { return Object.is(x, -0) ? "-0" : String(x); }
    r.push(vals.map(function (v) { return s(Math.floor(v)); }).join(), vals.map(function (v) { return s(Math.ceil(v)); }).join(), vals.map(function (v) { return s(Math.round(v)); }).join(), vals.map(function (v) { return s(Math.trunc(v)); }).join(), vals.map(function (v) { return s(Math.sign(v)); }).join(), vals.map(function (v) { return s(Math.abs(v)); }).join());
    r.push(vals.map(function (v) { return s(Math.sqrt(Math.abs(v))); }).join(), vals.map(function (v) { return s(Math.fround(v)); }).join(), vals.map(function (v) { return s(Math.clz32(v)); }).join());
    r.push(Math.max(), Math.min(), Math.max(1, 2, 3), Math.min(1, 2, 3), Math.max(NaN, 1), Math.min(1, NaN), Math.max(-0, 0), s(Math.max(-0, -0)), s(Math.min(0, -0)), Math.max(1, "3", [2]), Math.min([]), Math.max(undefined), Math.max(null, -1), Math.max("a"), Math.max(1, Infinity), Math.min(-Infinity, 5), Math.max.length, Math.min.length);
    r.push(Math.sqrt(16), Math.sqrt(2), Math.sqrt(0.25), Math.sqrt(-1), Math.sqrt(1e300 * 1e8), Math.sqrt(4.5e15), Math.sqrt(9007199254740991), Math.sqrt(5e-324), Math.cbrt(27) === 3, Math.cbrt(-8) === -2, Math.hypot(3, 4), Math.hypot(), Math.hypot(5), Math.hypot(1e200, 1e200) > 1e200, Math.hypot(NaN, Infinity));
    r.push(Math.pow(2, 10), Math.pow(2, 0.5) === Math.SQRT2, Math.pow(10, 2), Math.pow(10, -2), Math.pow(-8, 1 / 3), Math.pow(0, 0), Math.pow(NaN, 0), Math.pow(1, Infinity), Math.pow(0.5, 2), Math.pow(-2, 3), Math.pow(2, -1074), Math.pow(2, -1075), Math.pow(2, 1023) * 2);
    r.push(Math.PI.toFixed(10), Math.E.toFixed(10), Math.LN2.toFixed(10), Math.LN10.toFixed(10), Math.LOG2E.toFixed(10), Math.LOG10E.toFixed(10), Math.SQRT2.toFixed(10), Math.SQRT1_2.toFixed(10));
    r.push(Math.floor(-0.5), Math.ceil(-0.5), Math.round(0.49999999999999994), Math.round(-0.5000000000000001), Math.round(2.4999999999999996), Math.round(1e300), Math.trunc(-0.9), Math.sign("-3"), Math.sign(-Infinity), Math.floor("7.9"), Math.ceil(null), Math.round(undefined), Math.abs("-5"), Math.abs([]), Math.abs([-2]), Math.abs(null), Math.abs(-1e-300));
    var sum = 0;
    for (var i = -50; i <= 50; i++)
        sum += Math.floor(i / 7) + Math.ceil(i / 7) * 3 + Math.round(i / 7) * 5 + Math.trunc(i / 7) * 7 + Math.sign(i) * 11 + Math.abs(i);
    r.push(sum);
    r.push(Math.exp(0), Math.exp(1).toFixed(10), Math.log(1), Math.log(Math.E).toFixed(10), Math.log2(8), Math.log10(1000), Math.log2(1024), Math.log10(1e-5).toFixed(8), Math.sin(0), Math.cos(0), Math.sin(Math.PI / 2).toPrecision(10), Math.cos(Math.PI).toPrecision(10), Math.atan(1).toPrecision(10), Math.atan2(1, 1).toPrecision(10), Math.tan(Math.PI / 4).toPrecision(8), Math.asin(1).toPrecision(10), Math.acos(1), Math.sinh(0), Math.cosh(0), Math.tanh(0), Math.expm1(0), Math.log1p(0), Math.log(0), Math.log(-1), Math.exp(710), Math.exp(-746));
    return r;
}
var hot = 40;
