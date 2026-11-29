var hot = 50;

var values = [4982825621, 717314062, 8342151870, -435886846, 4356711831, 6914412147, -1, 255, 256, -129, 65535, 2147483648, 1.5, -1.5, 254.5, NaN];

function test() {
    var a = new Uint16Array(values.length);
    for (var i = 0; i < values.length; i++)
        a[i] = values[i];
    var r = [];
    for (var j = 0; j < a.length; j++)
        r.push(a[j]);
    return r;
}
