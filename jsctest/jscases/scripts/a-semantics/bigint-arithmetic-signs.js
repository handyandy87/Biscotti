function test() {
    var r = [];
    var vals = [0n, 1n, -1n, 7n, -7n, 2n ** 32n, -(2n ** 32n), 2n ** 64n + 3n, -(2n ** 64n) - 3n, 10n ** 30n];
    var q = [], m = [];
    for (var i = 0; i < vals.length; i++) {
        for (var j = 0; j < vals.length; j++) {
            if (vals[j] === 0n)
                continue;
            if (i % 3 === j % 3 || i < 4) {
                q.push(vals[i] / vals[j]);
                m.push(vals[i] % vals[j]);
            }
        }
    }
    r.push(q.join(), m.join());
    r.push(7n / 2n, -7n / 2n, 7n / -2n, -7n / -2n, 7n % 2n, -7n % 2n, 7n % -2n, -7n % -2n, 0n / -5n, -0n, 0n % -5n, (-5n) ** 3n, 2n ** 100n, (-2n) ** 63n, 0n ** 0n, 5n ** 0n);
    r.push(1n + 2n, 2n ** 64n - 1n, 2n ** 64n * -(2n ** 64n), -(2n ** 63n) - 1n, 123456789012345678901234567890n * 987654321098765432109876543210n, -5n - -5n, 3n * -0n, (10n ** 20n) % 97n, (2n ** 200n) / (2n ** 100n) === 2n ** 100n);
    var f = 1n;
    for (var i = 1n; i <= 30n; i++)
        f *= i;
    r.push(f, f.toString().length, f / (10n ** 20n), f % 1000000007n);
    var s = 0n;
    for (var i = 0; i < 100; i++)
        s += BigInt(i) * BigInt(i) - BigInt(i);
    r.push(s, -s, s << 3n, typeof s, !0n, !1n, -(-s) === s);
    var x = 5n;
    x++;
    x += 10n;
    x **= 2n;
    x -= 1n;
    x /= 3n;
    x %= 50n;
    r.push(x, ++x, x--, x);
    r.push(BigInt.asIntN(8, 255n), typeof Object(1n), Object(1n) + 1n, 5n == 5, 5n === 5, 0n == "", 1n == "1", 2n > 1, 2n < 2.5, [3n, 1n, 2n].sort().join(), [3n, 1n, 10n].sort().join(), [3n, 1n, 10n].sort(function (a, b) { return a < b ? -1 : a > b ? 1 : 0; }).join());
    try { 1n / 0n; } catch (e) { r.push(e.constructor.name); }
    try { 1n % 0n; } catch (e) { r.push(e.constructor.name); }
    try { 2n ** -1n; } catch (e) { r.push(e.constructor.name); }
    try { +1n; } catch (e) { r.push(e.constructor.name); }
    try { 1n >>> 1n; } catch (e) { r.push(e.constructor.name); }
    return r;
}
var hot = 30;
