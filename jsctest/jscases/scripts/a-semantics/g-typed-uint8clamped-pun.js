var hot = 50;

var values = [-3301522462, -6195580607, 8204709720, -7210203052, 6880225279, 978978842, -1, 255, 256, -129, 65535, 2147483648, 1.5, -1.5, 254.5, NaN];
var probe = new Uint8Array(new Uint16Array([1]).buffer)[0] === 1 ? "little" : "big";
var probe64 = new Uint8Array(new Float64Array([1]).buffer)[7] === 0x3f ? "little" : "big";

function pat(j) {
    return (j * 2654435761 + 40503) % 65536;
}

function order(little, big, total) {
    if (little === total && big < total)
        return "little";
    if (big === total && little < total)
        return "big";
    return "mixed " + little + "/" + big + "/" + total;
}

function test() {
    var a = new Uint8ClampedArray(values.length);
    for (var i = 0; i < values.length; i++)
        a[i] = values[i];
    var p = new Uint16Array(a.buffer);
    var view = new DataView(a.buffer);
    var little = 0, big = 0;
    for (var j = 0; j < p.length; j++) {
        if (p[j] === view.getUint16(j * 2, true))
            little++;
        if (p[j] === view.getUint16(j * 2, false))
            big++;
    }
    var read = order(little, big, p.length);
    for (var j = 0; j < p.length; j++)
        p[j] = pat(j);
    little = 0;
    big = 0;
    for (var i = 0; i < a.length; i++) {
        var shift = 8 * (i % 2);
        var word = pat(Math.floor(i / 2));
        if ((a[i] & 255) === ((word >>> shift) & 255))
            little++;
        if ((a[i] & 255) === ((word >>> (8 - shift)) & 255))
            big++;
    }
    return [probe, probe64, read, order(little, big, a.length)];
}
