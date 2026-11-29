var hot = 50;

var values = [-3754940177, 470036294, -1131353631, -6614148609, 3658163203, 2993705563, -1, 255, 256, -129, 65535, 2147483648, 1.5, -1.5, 254.5, NaN];
var nativeLittle = new Uint8Array(new Uint16Array([1]).buffer)[0] === 1;

function test() {
    var a = new Int8Array(values.length);
    for (var i = 0; i < values.length; i++)
        a[i] = values[i];
    var view = new DataView(a.buffer);
    var bytes = new Uint8Array(a.buffer);
    var sameNative = 0, sameOther = 0, littleBytes = [];
    for (var j = 0; j < a.length; j++) {
        var native = view.getInt8(j * 1, nativeLittle);
        var other = view.getInt8(j * 1, !nativeLittle);
        if (Object.is(native, a[j]))
            sameNative++;
        if (Object.is(other, a[j]))
            sameOther++;
        view.setInt8(j * 1, a[j], true);
        var b = [];
        for (var k = 0; k < 1; k++)
            b.push(bytes[j * 1 + k]);
        littleBytes.push(b.join("."));
        view.setInt8(j * 1, a[j], nativeLittle);
    }
    return [sameNative, sameOther > 0 && 1 > 1 ? "other order matched " + sameOther : "ok", littleBytes.join(" ")];
}
