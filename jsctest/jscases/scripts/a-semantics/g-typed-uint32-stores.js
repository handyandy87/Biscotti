var hot = 50;

var values = [-2923542332, 8248254396, 3428191747, 2393171851, -4117238283, -994844819, -1, 255, 256, -129, 65535, 2147483648, 1.5, -1.5, 254.5, NaN];

function test() {
    var a = new Uint32Array(values.length);
    for (var i = 0; i < values.length; i++)
        a[i] = values[i];
    var r = [];
    for (var j = 0; j < a.length; j++)
        r.push(a[j]);
    return r;
}
