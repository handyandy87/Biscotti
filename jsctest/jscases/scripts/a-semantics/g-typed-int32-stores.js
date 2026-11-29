var hot = 50;

var values = [7669076726, 7084895699, 7653032869, -2139701549, -4359408867, -3165974215, -1, 255, 256, -129, 65535, 2147483648, 1.5, -1.5, 254.5, NaN];

function test() {
    var a = new Int32Array(values.length);
    for (var i = 0; i < values.length; i++)
        a[i] = values[i];
    var r = [];
    for (var j = 0; j < a.length; j++)
        r.push(a[j]);
    return r;
}
