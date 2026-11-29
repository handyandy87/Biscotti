function test() {
    var r = [];
    var a = 0x7fffffff;
    a++;
    var b = -0x80000000;
    b--;
    var c = 0x7fffffff;
    var pre = ++c;
    var d = -0x80000000;
    var preD = --d;
    r.push(a, b, pre, c, preD, d);
    var n = -0x80000000;
    r.push(-n, -(-n), -(0), 1 / -(0), -(-0), 1 / -(-0));
    var z = 0;
    r.push(1 / -z, -z === 0, Object.is(-z, -0));
    var m = 0x7fffffff;
    var post = m++;
    r.push(post, m);
    var k = 2147483646;
    for (var i = 0; i < 5; i++)
        k++;
    r.push(k, k | 0);
    var q = -2147483647;
    for (var i = 0; i < 5; i++)
        q--;
    r.push(q, q | 0);
    var f = 0.5;
    f++;
    r.push(f, -f, f--, f);
    var big = 9007199254740992;
    big++;
    r.push(big, big - 1, big + 1);
    var s = "5";
    s++;
    var t = "x";
    t++;
    r.push(s, t, typeof s);
    var o = { v: 0x7fffffff };
    o.v++;
    o["v"] += 1;
    r.push(o.v);
    return r;
}
var hot = 100;
