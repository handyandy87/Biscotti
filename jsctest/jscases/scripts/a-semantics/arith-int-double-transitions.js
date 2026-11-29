function test() {
    var r = [];
    var x = 0;
    for (var i = 0; i < 100; i++) {
        x += i;
        if (i === 50)
            x += 0.5;
        if (i === 80)
            x = x | 0;
    }
    r.push(x);
    var y = 1;
    for (var i = 0; i < 40; i++)
        y *= 3;
    r.push(y, y | 0, y >>> 0, y % 1000);
    var z = 2147483640;
    for (var i = 0; i < 20; i++)
        z++;
    r.push(z, z | 0, z - 2147483648);
    var w = 10;
    for (var i = 0; i < 12; i++)
        w = w / 2;
    r.push(w, w * 4096, (w * 4096) | 0);
    var q = -5;
    for (var i = 0; i < 12; i++)
        q = q * q > 1e6 ? q / 1000 : q * 3 - 1;
    r.push(q);
    var m = 7;
    for (var i = 0; i < 30; i++)
        m = (m * 1103515245 + 12345) % 2147483648;
    r.push(m, Math.imul(m, m), (m * m) % 1000003);
    var acc = 0;
    for (var i = 0; i < 60; i++)
        acc += i % 3 === 0 ? i : i / 4;
    r.push(acc, Number.isInteger(acc));
    var neg = 0;
    for (var i = 0; i < 20; i++)
        neg = neg - i * 0;
    r.push(Object.is(neg, 0), 1 / neg);
    var big = 1;
    for (var i = 0; i < 70; i++)
        big = big * 2;
    r.push(big, big + 1 === big, (big - 1) | 0);
    var arr = [1, 2, 3];
    for (var i = 0; i < 10; i++)
        arr[i] = i < 5 ? i : i + 0.5;
    r.push(arr.join(), arr.reduce(function (a, b) { return a + b; }, 0));
    var mix = [];
    for (var i = 0; i < 10; i++)
        mix.push(i % 2 ? i : i * 1.5);
    r.push(mix.join(), mix.indexOf(3), mix.indexOf(3.0), mix.indexOf(4.5));
    return r;
}
var hot = 60;
