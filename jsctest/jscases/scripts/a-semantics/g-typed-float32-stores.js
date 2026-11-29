var hot = 50;

var values = [612370673.7980707, 906305844.7655752, 386759641.5396671, 313518206.4616034, -829075779.4286643, 848594179.9434557, 0.1, -0, NaN, Infinity, 1e40, 1.401298464324817e-45, 3.4028235677973366e38];

function test() {
    var a = new Float32Array(values.length);
    for (var i = 0; i < values.length; i++)
        a[i] = values[i];
    var r = [];
    for (var j = 0; j < a.length; j++)
        r.push(a[j]);
    return r;
}
