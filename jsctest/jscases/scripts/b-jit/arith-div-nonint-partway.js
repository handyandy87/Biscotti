var hot = 300;

function test() {
    var out = [];
    var s = 0;
    for (var i = 1; i < 80; i++) {
        var q = i < 50 ? (i * 6) / 3 : (i * 6) / 4;
        s += q;
        if (i === 49 || i === 50 || i === 51)
            out.push(q);
    }
    var h = 1024;
    for (var i = 0; i < 14; i++)
        h = h / 2;
    var m = [];
    for (var i = -5; i < 6; i++)
        m.push(i % 3);
    return [out, s, h, m.join(), 7 / 2 | 0, -7 / 2 | 0];
}
