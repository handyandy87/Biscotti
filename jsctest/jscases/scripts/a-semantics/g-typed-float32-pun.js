var hot = 50;

var values = [612370673.7980707, 906305844.7655752, 386759641.5396671, 313518206.4616034, -829075779.4286643, 848594179.9434557, 0.1, -0, NaN, Infinity, 1e40, 1.401298464324817e-45, 3.4028235677973366e38];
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
    var a = new Float32Array(values.length);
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
        if (Object.is(a[i], view.getFloat32(i * 4, true)))
            little++;
        if (Object.is(a[i], view.getFloat32(i * 4, false)))
            big++;
    }
    return [probe, probe64, read, order(little, big, a.length)];
}
