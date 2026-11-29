var hot = 50;

var values = [612370673.7980707, 906305844.7655752, 386759641.5396671, 313518206.4616034, -829075779.4286643, 848594179.9434557, 0.1, -0, NaN, Infinity, 1e40, 1.401298464324817e-45, 3.4028235677973366e38];
var nativeLittle = new Uint8Array(new Uint16Array([1]).buffer)[0] === 1;

function test() {
    var a = new Float32Array(values.length);
    for (var i = 0; i < values.length; i++)
        a[i] = values[i];
    var view = new DataView(a.buffer);
    var bytes = new Uint8Array(a.buffer);
    var sameNative = 0, sameOther = 0, littleBytes = [];
    for (var j = 0; j < a.length; j++) {
        var native = view.getFloat32(j * 4, nativeLittle);
        var other = view.getFloat32(j * 4, !nativeLittle);
        if (Object.is(native, a[j]))
            sameNative++;
        if (Object.is(other, a[j]))
            sameOther++;
        view.setFloat32(j * 4, a[j], true);
        var b = [];
        for (var k = 0; k < 4; k++)
            b.push(bytes[j * 4 + k]);
        littleBytes.push(b.join("."));
        view.setFloat32(j * 4, a[j], nativeLittle);
    }
    return [sameNative, sameOther > 0 && 4 > 1 ? "other order matched " + sameOther : "ok", littleBytes.join(" ")];
}
