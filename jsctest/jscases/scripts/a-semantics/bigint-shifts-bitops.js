function test() {
    var r = [];
    r.push(1n << 100n, -1n << 100n, (1n << 100n) >> 99n, -5n >> 1n, -1n >> 100n, 5n >> 100n, 5n << -1n, -5n << -1n, 1n >> -3n, 255n >> 4n, -255n >> 4n, -256n >> 4n, 0n << 1000n);
    r.push(5n & 3n, 5n | 3n, 5n ^ 3n, ~5n, ~-1n, ~0n, -5n & 3n, -5n | 3n, -5n ^ 3n, -5n & -3n, -5n | -3n, -5n ^ -3n, (2n ** 70n) & (2n ** 70n - 1n), (2n ** 70n) | 1n, -(2n ** 70n) & 0xffn, (-(2n ** 70n) | 5n) % 1000n, ~(2n ** 70n));
    var ops = [];
    var big = [0n, 1n, -1n, 2n ** 64n, -(2n ** 64n), 2n ** 64n - 1n, 0xdeadbeefcafebaben, -0xdeadbeefcafebaben];
    for (var i = 0; i < big.length; i++)
        for (var j = 0; j < big.length; j++)
            ops.push((big[i] & big[j]) + (big[i] | big[j]) * 3n + (big[i] ^ big[j]) * 5n);
    r.push(ops.join().length, ops[9], ops[27], ops[63]);
    var cnt = 0n;
    for (var v = 0xfffffffffn; v; v >>= 1n)
        cnt++;
    r.push(cnt);
    var pop = 0;
    for (var v = 0x123456789abcdefn; v > 0n; v &= v - 1n)
        pop++;
    r.push(pop);
    r.push(BigInt.asUintN(64, -1n) >> 32n, BigInt.asIntN(64, 0xffffffffffffffffn), BigInt.asIntN(32, 0x80000000n) === -2147483648n, BigInt.asUintN(64, 1n << 64n), BigInt.asUintN(64, ~0n), (1n << 63n) - 1n === 0x7fffffffffffffffn);
    var x = 0xffn;
    x <<= 8n;
    x |= 0xaan;
    x ^= 0x0fn;
    x &= ~0xf0n;
    x >>= 1n;
    r.push(x, x.toString(2), x.toString(16));
    var h = 14695981039346656037n;
    for (var i = 0; i < 20; i++) {
        h ^= BigInt(i * 7);
        h = (h * 1099511628211n) & 0xffffffffffffffffn;
    }
    r.push(h, h.toString(16));
    try { 1n << (2n ** 64n); } catch (e) { r.push(e.constructor.name); }
    try { 1n & 1; } catch (e) { r.push(e.constructor.name); }
    return r;
}
var hot = 50;
