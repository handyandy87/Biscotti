function test() {
    var r = [];
    var n = 2000;
    var sieve = new Uint8Array(n + 1);
    var primes = [];
    for (var i = 2; i <= n; i++) {
        if (!sieve[i]) {
            primes.push(i);
            for (var j = i * i; j <= n; j += i)
                sieve[j] = 1;
        }
    }
    r.push(primes.length, primes[primes.length - 1], primes.slice(0, 10).join());
    function gcd(a, b) { while (b) { var t = a % b; a = b; b = t; } return a; }
    var g = 0;
    for (var i = 1; i < 200; i++)
        g += gcd(i * 12, 360) + gcd(i, 97) * 3;
    r.push(g, gcd(1071, 462), gcd(2 ** 31, 2 ** 20), gcd(0, 5), gcd(1e15, 3e10));
    function collatz(x) { var s = 0; while (x !== 1) { x = x % 2 ? 3 * x + 1 : x / 2; s++; } return s; }
    var best = 0, bestN = 0;
    for (var i = 1; i < 300; i++) {
        var c = collatz(i);
        if (c > best) { best = c; bestN = i; }
    }
    r.push(best, bestN, collatz(27), collatz(97));
    function modpow(b, e, m) { var res = 1; b %= m; while (e > 0) { if (e & 1) res = res * b % m; b = b * b % m; e >>= 1; } return res; }
    r.push(modpow(2, 100, 1000007), modpow(3, 200, 99991), modpow(7, 12345, 65521));
    var fibs = [0, 1];
    for (var i = 2; i < 80; i++)
        fibs.push(fibs[i - 1] + fibs[i - 2]);
    r.push(fibs[40], fibs[78], fibs[79], fibs[79] - fibs[78] === fibs[77], String(fibs[79]).length);
    var digits = 0;
    for (var i = 1; i < 500; i++) {
        var x = i * i;
        while (x) { digits += x % 10; x = Math.floor(x / 10); }
    }
    r.push(digits);
    var isqrt = function (v) { var x = Math.floor(Math.sqrt(v)); while (x * x > v) x--; while ((x + 1) * (x + 1) <= v) x++; return x; };
    var sq = 0;
    for (var i = 0; i < 300; i++)
        sq += isqrt(i * 1234567 + 3);
    r.push(sq);
    var tri = 0, pent = 0;
    for (var i = 1; i < 300; i++) {
        tri += i * (i + 1) / 2;
        pent += i * (3 * i - 1) / 2;
    }
    r.push(tri, pent);
    var perms = 0;
    (function permute(arr, k) { if (k === arr.length) { perms++; return; } for (var i = k; i < arr.length; i++) { var t = arr[k]; arr[k] = arr[i]; arr[i] = t; permute(arr, k + 1); t = arr[k]; arr[k] = arr[i]; arr[i] = t; } })([1, 2, 3, 4, 5, 6], 0);
    r.push(perms);
    var queens = 0;
    (function place(row, cols, d1, d2) { if (row === 6) { queens++; return; } for (var c = 0; c < 6; c++) { if ((cols >> c) & 1 || (d1 >> (row + c)) & 1 || (d2 >> (row - c + 6)) & 1) continue; place(row + 1, cols | 1 << c, d1 | 1 << (row + c), d2 | 1 << (row - c + 6)); } })(0, 0, 0, 0);
    r.push(queens);
    return r;
}
var hot = 20;
