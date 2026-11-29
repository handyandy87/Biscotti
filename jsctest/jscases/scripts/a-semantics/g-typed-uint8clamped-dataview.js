var hot = 50;

var values = [-3301522462, -6195580607, 8204709720, -7210203052, 6880225279, 978978842, -1, 255, 256, -129, 65535, 2147483648, 1.5, -1.5, 254.5, NaN];
var nativeLittle = new Uint8Array(new Uint16Array([1]).buffer)[0] === 1;

function test() {
    var a = new Uint8ClampedArray(values.length);
    for (var i = 0; i < values.length; i++)
        a[i] = values[i];
    var view = new DataView(a.buffer);
    var bytes = new Uint8Array(a.buffer);
    var sameNative = 0, sameOther = 0, littleBytes = [];
    for (var j = 0; j < a.length; j++) {
        var native = view.getUint8(j * 1, nativeLittle);
        var other = view.getUint8(j * 1, !nativeLittle);
        if (Object.is(native, a[j]))
            sameNative++;
        if (Object.is(other, a[j]))
            sameOther++;
        view.setUint8(j * 1, a[j], true);
        var b = [];
        for (var k = 0; k < 1; k++)
            b.push(bytes[j * 1 + k]);
        littleBytes.push(b.join("."));
        view.setUint8(j * 1, a[j], nativeLittle);
    }
    return [sameNative, sameOther > 0 && 1 > 1 ? "other order matched " + sameOther : "ok", littleBytes.join(" ")];
}
