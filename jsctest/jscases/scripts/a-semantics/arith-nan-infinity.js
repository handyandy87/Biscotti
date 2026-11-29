function test() {
    var r = [];
    var n = NaN, inf = Infinity;
    r.push(n === n, n !== n, n == n, Object.is(n, NaN), isNaN(n), Number.isNaN("x"), isNaN("x"), [n].includes(n), [n].indexOf(n));
    r.push(n + 1, n * 0, 0 * inf, inf - inf, inf + inf, -inf - inf, inf * -1, inf / inf, 1 / inf, -1 / inf, inf % 2);
    r.push(n < 1, n > 1, n <= n, n >= n, 1 < n, inf > 1e308, -inf < -1e308, inf === inf, inf >= inf);
    r.push(Math.max(1, n), Math.min(n, 1), Math.max(inf, 1), Math.min(-inf, 1), Math.abs(-inf), Math.sign(n));
    r.push(n | 0, inf | 0, -inf | 0, n >>> 0, inf >>> 0, n << 3, ~n, ~inf, !n, !!inf);
    r.push(typeof n, String(inf), String(-inf), String(n), inf + "", Number.isFinite(inf), isFinite("12"), isFinite(n));
    r.push(Number.MAX_VALUE * 2, Number.MAX_VALUE + 1 === Number.MAX_VALUE, -Number.MAX_VALUE * 2, Number.MAX_VALUE * 1.0000000000000002);
    var s = 0, cnt = 0;
    var arr = [1, n, 3, inf, -inf, 0, -0];
    for (var i = 0; i < arr.length; i++) {
        for (var j = 0; j < arr.length; j++) {
            var v = arr[i] + arr[j];
            if (v !== v)
                cnt++;
            else if (isFinite(v))
                s += v;
            else
                cnt += 100;
        }
    }
    r.push(s, cnt);
    var m = [n, 1, inf, -inf].sort(function (a, b) { return a === a && b === b ? a - b : (a === a ? -1 : (b === b ? 1 : 0)); });
    r.push(m);
    r.push(1 / 0 === inf, -1 / 0 === -inf, 0 / 0 !== 0 / 0, 2 ** 1024, -(2 ** 1024), 2 ** -1075, 2 ** -1074);
    return r;
}
var hot = 100;
