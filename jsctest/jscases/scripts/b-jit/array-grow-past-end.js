var hot = 300;

function test() {
    var a = [];
    for (var i = 0; i < 60; i++)
        a[i] = i * 2;
    var b = [1];
    for (var i = 0; i < 40; i++)
        b[b.length + (i % 3)] = i;
    var c = [];
    for (var i = 0; i < 20; i++)
        c[i * 5] = i;
    return [a.length, a[59], b.length, b.indexOf(39), c.length, c[95], c[96], Object.keys(c).length];
}
