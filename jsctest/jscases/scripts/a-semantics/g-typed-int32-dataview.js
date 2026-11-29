var hot = 50;

var values = [7669076726, 7084895699, 7653032869, -2139701549, -4359408867, -3165974215, -1, 255, 256, -129, 65535, 2147483648, 1.5, -1.5, 254.5, NaN];
var nativeLittle = new Uint8Array(new Uint16Array([1]).buffer)[0] === 1;

function test() {
    var a = new Int32Array(values.length);
    for (var i = 0; i < values.length; i++)
        a[i] = values[i];
    var view = new DataView(a.buffer);
    var bytes = new Uint8Array(a.buffer);
    var sameNative = 0, sameOther = 0, littleBytes = [];
    for (var j = 0; j < a.length; j++) {
        var native = view.getInt32(j * 4, nativeLittle);
        var other = view.getInt32(j * 4, !nativeLittle);
        if (Object.is(native, a[j]))
            sameNative++;
        if (Object.is(other, a[j]))
            sameOther++;
        view.setInt32(j * 4, a[j], true);
        var b = [];
        for (var k = 0; k < 4; k++)
            b.push(bytes[j * 4 + k]);
        littleBytes.push(b.join("."));
        view.setInt32(j * 4, a[j], nativeLittle);
    }
    return [sameNative, sameOther > 0 && 4 > 1 ? "other order matched " + sameOther : "ok", littleBytes.join(" ")];
}
