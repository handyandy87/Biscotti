function test() {
    var r = [];
    for (var radix = 2; radix <= 36; radix++)
        r.push(parseInt("7a1z", radix));
    r.push(parseInt("  42"), parseInt("\n\t 42abc"), parseInt("0x1f"), parseInt("0X1F"), parseInt("0x"), parseInt("-0x1f"), parseInt("+0x1f"), parseInt("0x1f", 16), parseInt("0x1f", 10), parseInt("0b11"), parseInt("0o17"), parseInt("011"));
    r.push(parseInt("-42"), parseInt("+42"), parseInt("- 42"), parseInt(""), parseInt("abc"), parseInt("12", 1), parseInt("12", 37), parseInt("12", 0), parseInt("12", -1), parseInt("12", 2.9), parseInt("12", "16"), parseInt("12", NaN), parseInt("12", 2 ** 32 + 16));
    r.push(parseInt("123456789012345678901234567890"), parseInt("9007199254740993"), parseInt("1".repeat(400)), parseInt("0".repeat(50) + "7"), parseInt("ffffffffffffffffffff", 16), parseInt("1".repeat(64), 2), parseInt("1".repeat(54), 2), parseInt("zzzzzzzzzzzzzzzz", 36));
    r.push(parseInt(1e21), parseInt(0.0000005), parseInt(-0.5), parseInt(null), parseInt("Infinity"), parseInt(15.99), parseInt("1e3"), parseInt(" 1 2 "), parseInt("\u00a012"), parseInt("2147483648"), parseInt("-2147483649"), parseInt("4294967296"));
    r.push(Object.is(parseInt("-0"), -0), Object.is(parseInt(-0), 0), parseInt("10", 8) + parseInt("10", 16));
    var s = 0;
    for (var i = 0; i < 100; i++)
        s += parseInt(String(i * 7919), 10) + parseInt((i * 31).toString(16), 16) + parseInt((i * 5).toString(2), 2);
    r.push(s);
    return r;
}
var hot = 100;
