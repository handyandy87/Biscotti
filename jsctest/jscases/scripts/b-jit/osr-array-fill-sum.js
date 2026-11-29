var hot = 20;

function test() {
    var a = new Array(3000);
    for (var i = 0; i < a.length; i++)
        a[i] = i % 17;
    var s = 0;
    for (var r = 0; r < 10; r++)
        for (var i = 0; i < a.length; i++)
            s += a[i] * r;
    var d = [];
    for (var i = 0; i < 3000; i++)
        d.push(i * 0.5);
    var t = 0;
    for (var i = 0; i < d.length; i++)
        t += d[i];
    return [s, t, a.length, d.length];
}
