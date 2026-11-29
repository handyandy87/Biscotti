function test() {
    var r = [];
    function E(f) {
        try { return f(); } catch (e) { return e.constructor.name; }
    }
    r.push(BigInt("123"), BigInt("  42  "), BigInt(""), BigInt("0x1f"), BigInt("0b101"), BigInt("0o17"), BigInt("-5"), BigInt(" -0 "), BigInt(true), BigInt(false), BigInt(10), BigInt(-0), BigInt(2 ** 53), BigInt(1e21), BigInt(Number.MAX_SAFE_INTEGER), BigInt("9".repeat(40)), BigInt(2 ** 70));
    r.push(E(function () { return BigInt("1.5"); }), E(function () { return BigInt("abc"); }), E(function () { return BigInt("1n"); }), E(function () { return BigInt("-0x1"); }), E(function () { return BigInt(1.5); }), E(function () { return BigInt(NaN); }), E(function () { return BigInt(Infinity); }), E(function () { return BigInt(undefined); }), E(function () { return BigInt(null); }), E(function () { return BigInt(Symbol()); }), E(function () { return new BigInt(1); }), E(function () { return BigInt("1e3"); }), E(function () { return BigInt("+5"); }));
    r.push((255n).toString(), (255n).toString(2), (255n).toString(16), (255n).toString(36), (-255n).toString(36), (2n ** 100n).toString(36), (2n ** 100n).toString(2).length, (10n ** 30n).toString(7), (0n).toString(2), E(function () { return (1n).toString(1); }), E(function () { return (1n).toString(37); }));
    r.push(1n < 2, 2n > 1, 1n < 1.5, 2n > 1.5, 1n == 1, 1n == 1.5, 0n == -0, 1n < NaN, 1n > NaN, 1n == NaN, 2n ** 64n > 1.8446744073709552e19, 2n ** 64n == 1.8446744073709552e19, 2n ** 64n + 1n > 1.8446744073709552e19, 2n ** 53n + 1n > 2 ** 53, 2n ** 53n + 1n == 2 ** 53, 5n < Infinity, -5n > -Infinity, 1n < "2", 2n > "1", 1n == "1", 1n == "1.0", 1n == "x", 10n < "9", "10" < 9n, 1n < true, 1n == true, 0n == false, 1n == [1], 5n == { valueOf: function () { return 5; } });
    r.push(Number(5n), Number(-(2n ** 64n)), parseInt("5n"), parseFloat(5n), Number("5n"), String(5n), 5n + "", `${5n}`, JSON.stringify({ a: String(1n) }), E(function () { return JSON.stringify({ a: 1n }); }), typeof 1n, typeof BigInt(1), typeof Object(1n), Object(2n) * 3n, 1n ? "truthy" : "falsy", 0n ? "truthy" : "falsy", 0n || "or", 1n && "and", 0n ?? "nn");
    r.push(E(function () { return 1n + 1; }), E(function () { return 1n * 1.5; }), E(function () { return Math.max(1n); }), E(function () { return Math.abs(1n); }), E(function () { return 1n + undefined; }), E(function () { return 1n + null; }), E(function () { return 1n + {}; }), E(function () { return [1n] + 1n; }), E(function () { return +"1n"; }), E(function () { return Number.isInteger(1n); }), E(function () { return isNaN(1n); }), E(function () { return new Array(1n); }), E(function () { return [1, 2, 3][1n]; }), E(function () { return ({ 1: "one" })[1n]; }), E(function () { return "abc".charAt(1n); }), E(function () { return 5n ** 2; }), E(function () { return -(2n ** 63n); }), E(function () { return ~~1n; }));
    r.push(1n + "1", "1" + 1n, 1n + [2], [1n, 2n].join(), `${[1n]}`, String([1n, [2n]]), [1n, 2, 3n].includes(3), [1n].indexOf(1), [1n].includes(1n), new Set([1n, 1n, 1]).size, new Map([[1n, "a"]]).get(1n), Object.is(0n, -0n), BigInt.prototype.toString.call(Object(5n)), BigInt.asIntN(64, BigInt(2 ** 63)));
    var seen = {};
    seen[5n] = "k";
    r.push(Object.keys(seen).join(), seen[5], seen["5"]);
    return r;
}
var hot = 40;
