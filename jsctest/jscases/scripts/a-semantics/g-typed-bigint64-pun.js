var hot = 50;

var values = [-897791987191267452439n, 776150808875549851131n, -261789684155592989036n, -736902707504989043403n, -704296042732345403849n, 634139254081602072330n, 0n, -1n, 9223372036854775807n, -9223372036854775808n, 18446744073709551615n];
var probe = new Uint8Array(new Uint16Array([1]).buffer)[0] === 1 ? "little" : "big";
var probe64 = new Uint8Array(new Float64Array([1]).buffer)[7] === 0x3f ? "little" : "big";

function pat(j) {
    return (j * 2654435761 + 40503) % 4294967296;
}

function order(little, big, total) {
    if (little === total && big < total)
        return "little";
    if (big === total && little < total)
        return "big";
    return "mixed " + little + "/" + big + "/" + total;
}

function test() {
    var a = new BigInt64Array(values.length);
    for (var i = 0; i < values.length; i++)
        a[i] = values[i];
    var p = new Uint32Array(a.buffer);
    var view = new DataView(a.buffer);
    var little = 0, big = 0;
    for (var j = 0; j < p.length; j++) {
        if (p[j] === view.getUint32(j * 4, true))
            little++;
        if (p[j] === view.getUint32(j * 4, false))
            big++;
    }
    var read = order(little, big, p.length);
    for (var j = 0; j < p.length; j++)
        p[j] = pat(j);
    little = 0;
    big = 0;
    for (var i = 0; i < a.length; i++) {
        if (Object.is(a[i], view.getBigInt64(i * 8, true)))
            little++;
        if (Object.is(a[i], view.getBigInt64(i * 8, false)))
            big++;
    }
    return [probe, probe64, read, order(little, big, a.length)];
}
