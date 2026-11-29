var hot = 50;

var values = [-897791987191267452439n, 776150808875549851131n, -261789684155592989036n, -736902707504989043403n, -704296042732345403849n, 634139254081602072330n, 0n, -1n, 9223372036854775807n, -9223372036854775808n, 18446744073709551615n];
var nativeLittle = new Uint8Array(new Uint16Array([1]).buffer)[0] === 1;

function test() {
    var a = new BigInt64Array(values.length);
    for (var i = 0; i < values.length; i++)
        a[i] = values[i];
    var view = new DataView(a.buffer);
    var bytes = new Uint8Array(a.buffer);
    var sameNative = 0, sameOther = 0, littleBytes = [];
    for (var j = 0; j < a.length; j++) {
        var native = view.getBigInt64(j * 8, nativeLittle);
        var other = view.getBigInt64(j * 8, !nativeLittle);
        if (Object.is(native, a[j]))
            sameNative++;
        if (Object.is(other, a[j]))
            sameOther++;
        view.setBigInt64(j * 8, a[j], true);
        var b = [];
        for (var k = 0; k < 8; k++)
            b.push(bytes[j * 8 + k]);
        littleBytes.push(b.join("."));
        view.setBigInt64(j * 8, a[j], nativeLittle);
    }
    return [sameNative, sameOther > 0 && 8 > 1 ? "other order matched " + sameOther : "ok", littleBytes.join(" ")];
}
