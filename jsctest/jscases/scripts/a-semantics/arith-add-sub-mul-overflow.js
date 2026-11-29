function test() {
    var r = [];
    var vals = [0, 1, -1, 2, 0x7fffffff, -0x80000000, 0x7ffffffe, 65535, 65536, 46341, -46341, 0x40000000, -0x40000000];
    var sum = 0, dif = 0, prod = 0;
    for (var i = 0; i < vals.length; i++) {
        for (var j = 0; j < vals.length; j++) {
            var a = vals[i], b = vals[j];
            var s = a + b, d = a - b, m = a * b;
            sum += s % 1000003;
            dif += d % 1000003;
            prod += m % 1000003;
            if (s !== s + 0 || (s | 0) !== s && Math.abs(s) < 0x80000000)
                r.push("bad");
        }
    }
    r.push(sum, dif, prod);
    r.push(0x7fffffff + 1, 0x7fffffff + 0x7fffffff, -0x80000000 - 1, -0x80000000 + -0x80000000);
    r.push(46341 * 46341, 46340 * 46340, 65536 * 65536, 65536 * 32768, -65536 * 32768, 0x7fffffff * 0x7fffffff);
    r.push(0x7fffffff * -1, -0x80000000 * -1, -0x80000000 * 1, 3 * 0x2aaaaaab, 0x10000 * 0x8000 * 2);
    var x = 0x7fffffff;
    x += 1;
    var y = -0x80000000;
    y -= 1;
    var z = 0x40000000;
    z *= 2;
    r.push(x, y, z, (x | 0), (y | 0), (z | 0));
    return r;
}
var hot = 60;
