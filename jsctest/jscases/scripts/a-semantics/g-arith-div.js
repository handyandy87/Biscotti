var hot = 30;

var values = [0, 1, -1, 2, 7, -7, 31, 32, 33, 2147483647, -2147483648, 2147483648, 4294967295, 4294967296, 65535, -65536, 0.5, -0.5, 1.5, -2.5, 0.1, 1e21, -1e-7, 4294967296.5, 9007199254740993, -0, NaN, Infinity, -Infinity, "3", "-0x10", " 12 ", "", "abc", null, undefined, true, false, [5], { valueOf: function () { return 6; } }, 171384.87024458335, -14.0, 162912.71639082883, 578856.8598016694, 1348142177.0, -14.75];

function op(a, b) {
    return a / b;
}

function test() {
    var r = [];
    for (var i = 0; i < values.length; i++) {
        for (var j = 0; j < values.length; j++)
            r.push(op(values[i], values[j]));
    }
    return r;
}
