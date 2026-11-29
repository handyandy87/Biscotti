var hot = 50;

var values = [-489179851.9241439, 179948932.91006064, -473334531.86411846, 712005540.3766277, 860982581.651248, -140796.5800999403, 0.1, -0, NaN, Infinity, 1e40, 1.401298464324817e-45, 3.4028235677973366e38];
var nativeLittle = new Uint8Array(new Uint16Array([1]).buffer)[0] === 1;

function test() {
    var a = new Float64Array(values.length);
    for (var i = 0; i < values.length; i++)
        a[i] = values[i];
    var view = new DataView(a.buffer);
    var bytes = new Uint8Array(a.buffer);
    var sameNative = 0, sameOther = 0, littleBytes = [];
    for (var j = 0; j < a.length; j++) {
        var native = view.getFloat64(j * 8, nativeLittle);
        var other = view.getFloat64(j * 8, !nativeLittle);
        if (Object.is(native, a[j]))
            sameNative++;
        if (Object.is(other, a[j]))
            sameOther++;
        view.setFloat64(j * 8, a[j], true);
        var b = [];
        for (var k = 0; k < 8; k++)
            b.push(bytes[j * 8 + k]);
        littleBytes.push(b.join("."));
        view.setFloat64(j * 8, a[j], nativeLittle);
    }
    return [sameNative, sameOther > 0 && 8 > 1 ? "other order matched " + sameOther : "ok", littleBytes.join(" ")];
}
