function test() {
    var r = [];
    var min = -0x80000000, one = -1, zero = 0;
    r.push(min / one, min % one, 1 / (min % one), (min / one) | 0);
    r.push(5 % one, -5 % one, 1 / (-5 % one), 0 % one, 1 / (0 % one));
    r.push(zero / zero, 5 / zero, -5 / zero, 5 % zero, 0 / 5, 1 / (0 / -5));
    r.push(7 / 2, -7 / 2, (7 / 2) | 0, (-7 / 2) | 0, Math.trunc(-7 / 2), Math.floor(-7 / 2));
    r.push(7 % 3, -7 % 3, 7 % -3, -7 % -3, 1 / (-6 % 3), 1 / (6 % 3), 1 / (-6 % -3));
    r.push(0x7fffffff % 2, min % 2, 1 / (min % 2), min % 0x7fffffff, 0x7fffffff % min);
    r.push(2147483648 % 7, 4294967296 % 7, 4294967297 % 4294967296);
    var s = 0;
    for (var i = -20; i <= 20; i++)
        for (var j = -7; j <= 7; j++)
            if (j !== 0)
                s += (i % j) * 3 + (i / j | 0) + Math.floor(i / j);
    r.push(s);
    r.push(5.5 % 2, -5.5 % 2, 5 % 2.5, 1e308 % 3, 3 % 1e308, 3 % Infinity, Infinity % 3, 3 % NaN);
    return r;
}
var hot = 100;
