var hot = 50;

var values = [-3301522462, -6195580607, 8204709720, -7210203052, 6880225279, 978978842, -1, 255, 256, -129, 65535, 2147483648, 1.5, -1.5, 254.5, NaN];

function test() {
    var a = new Uint8ClampedArray(values.length);
    for (var i = 0; i < values.length; i++)
        a[i] = values[i];
    var r = [];
    for (var j = 0; j < a.length; j++)
        r.push(a[j]);
    return r;
}
