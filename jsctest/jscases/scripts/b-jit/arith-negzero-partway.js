var hot = 300;

function test() {
    var out = [];
    var s = 0;
    for (var i = -30; i < 30; i++) {
        var p = i * 5;
        var z = i * -1 * 0;
        s += p;
        if (i === -1 || i === 0 || i === 1)
            out.push(p, z, 1 / z, Object.is(z, -0), 0 / i);
    }
    var w = [];
    for (var i = 0; i < 20; i++)
        w.push(Object.is((i - 10) * 0, -0) ? 1 : 0);
    return [out.join(), s, w.join("")];
}
