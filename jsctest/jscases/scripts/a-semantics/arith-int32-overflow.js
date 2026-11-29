function test() {
    var r = [];
    var a = 0x7fffffff;
    r.push(a + 1, a * 2, -a - 2, (a + 1) | 0, a * a, (-0x80000000) / -1, (-0x80000000 | 0) * -1);
    var s = 0;
    for (var i = 0; i < 40; i++)
        s += 0x10000000;
    r.push(s, s | 0, s >>> 0);
    return r;
}
