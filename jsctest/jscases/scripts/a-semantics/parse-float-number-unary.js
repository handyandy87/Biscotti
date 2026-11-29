function test() {
    var r = [];
    r.push(parseFloat("3.14abc"), parseFloat("  -2.5e3x"), parseFloat(".5"), parseFloat("5."), parseFloat("-.5e-2"), parseFloat("1e"), parseFloat("1e+"), parseFloat("e5"), parseFloat("Infinityx"), parseFloat("-Infinity"), parseFloat("infinity"), parseFloat("0x10"), parseFloat("1_000"), parseFloat(""), parseFloat("1.2.3"));
    r.push(parseFloat("1e400"), parseFloat("-1e400"), parseFloat("1e-400"), parseFloat("5e-324"), parseFloat("2.4703282292062327e-324"), parseFloat("2.4703282292062328e-324"), parseFloat("1.7976931348623157e308"), parseFloat("1.7976931348623159e308"), parseFloat("0.1e1"), parseFloat("123456789012345678901234567890"));
    r.push(Number(""), Number("  "), Number("12"), Number(" 12 "), Number("12px"), Number("0x1f"), Number("0b101"), Number("0o17"), Number("-0x1f"), Number("1e3"), Number("1_0"), Number(".5"), Number("5."), Number("+5"), Number("--5"), Number("Infinity"), Number("-Infinity"), Number("infinity"), Number("\n7\t"));
    r.push(Number(null), Number(undefined), Number(true), Number(false), Number([]), Number([7]), Number([1, 2]), Number({}), Number(new Date(5)), Number("1".repeat(30)), Number(12n), Number("0.0000001"), Number("1e21"), Number("9007199254740993"));
    r.push(+"", +" ", +"1.5", +"abc", +"0x10", +"1e1000", +[], +[[]], +[[3]], +{ valueOf: function () { return 9; } }, +{ toString: function () { return "8"; } }, +null, +undefined, +true, +"\u00a05\u2003");
    var t = [];
    for (var i = 0; i < 20; i++)
        t.push(+("" + i + "." + (i * 3)));
    r.push(t.join());
    r.push(+"4.9406564584124654e-324", +"1.0000000000000002", +"1.00000000000000011102230246251565404236316680908203125", +"1.00000000000000011102230246251565404236316680908203126");
    return r;
}
var hot = 100;
