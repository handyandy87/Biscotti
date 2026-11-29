var hot = 30;

var values = [0, 1, -1, 2, 7, -7, 31, 32, 33, 2147483647, -2147483648, 2147483648, 4294967295, 4294967296, 65535, -65536, 0.5, -0.5, 1.5, -2.5, 0.1, 1e21, -1e-7, 4294967296.5, 9007199254740993, -0, NaN, Infinity, -Infinity, "3", "-0x10", " 12 ", "", "abc", null, undefined, true, false, [5], { valueOf: function () { return 6; } }, -638584421.0, -305777.6271258248, 362639.78552373825, 491731.5487753586, "10", "9", "a", "B", 0n, -1n, Symbol.iterator];

function cmp(a, b) {
    return a == b;
}

function test() {
    var bits = "";
    var count = 0;
    for (var i = 0; i < values.length; i++) {
        for (var j = 0; j < values.length; j++) {
            var t = cmp(values[i], values[j]);
            bits += t ? "1" : "0";
            if (t)
                count++;
        }
    }
    return [count, bits];
}
