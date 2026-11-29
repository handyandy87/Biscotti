var hot = 20;

function test() {
    var s = 0;
    for (var i = 0; i < 50000; i++)
        s += i;
    var t = 0;
    for (var i = 1; i <= 20000; i++)
        t += i * i % 7;
    return [s, s === 50000 * 49999 / 2, t];
}
