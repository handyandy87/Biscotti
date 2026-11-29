var hot = 300;

function test() {
    var a = 1;
    var s = 0;
    var out = [];
    for (var i = 0; i < 60; i++) {
        a = a * 3;
        s = s + a;
        if (i === 18 || i === 19 || i === 20 || i === 40)
            out.push(a);
    }
    var x = 2147483000;
    for (var i = 0; i < 40; i++)
        x = x + 30;
    var y = -2147483000;
    for (var i = 0; i < 40; i++)
        y = y - 30;
    return [out, s, x, y];
}
