var hot = 50;

var values = [7034771354, 2817688241, 3845780688, -6119412711, 2786580192, -3644864930, -1, 255, 256, -129, 65535, 2147483648, 1.5, -1.5, 254.5, NaN];
var nativeLittle = new Uint8Array(new Uint16Array([1]).buffer)[0] === 1;

function test() {
    var a = new Int16Array(values.length);
    for (var i = 0; i < values.length; i++)
        a[i] = values[i];
    var view = new DataView(a.buffer);
    var bytes = new Uint8Array(a.buffer);
    var sameNative = 0, sameOther = 0, littleBytes = [];
    for (var j = 0; j < a.length; j++) {
        var native = view.getInt16(j * 2, nativeLittle);
        var other = view.getInt16(j * 2, !nativeLittle);
        if (Object.is(native, a[j]))
            sameNative++;
        if (Object.is(other, a[j]))
            sameOther++;
        view.setInt16(j * 2, a[j], true);
        var b = [];
        for (var k = 0; k < 2; k++)
            b.push(bytes[j * 2 + k]);
        littleBytes.push(b.join("."));
        view.setInt16(j * 2, a[j], nativeLittle);
    }
    return [sameNative, sameOther > 0 && 2 > 1 ? "other order matched " + sameOther : "ok", littleBytes.join(" ")];
}
