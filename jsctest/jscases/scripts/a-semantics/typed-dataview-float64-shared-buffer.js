function test() {
    var r = [];
    var little = new Uint8Array(new Uint16Array([1]).buffer)[0] === 1;
    var buf = new ArrayBuffer(32);
    var f64 = new Float64Array(buf);
    var f32 = new Float32Array(buf);
    var u32 = new Uint32Array(buf);
    var u16 = new Uint16Array(buf);
    var dv = new DataView(buf);
    var vals = [1, -1, 0.1, 1e300, 5e-324, NaN, Infinity, -0, 123456.789, 2 ** 53, -2.5];
    var rows = [];
    for (var i = 0; i < vals.length; i++) {
        f64[i % 4] = vals[i];
        var hi = dv.getUint32((i % 4) * 8 + (little ? 4 : 0), little);
        var lo = dv.getUint32((i % 4) * 8 + (little ? 0 : 4), little);
        var nativeLo = u32[(i % 4) * 2 + (little ? 0 : 1)];
        var nativeHi = u32[(i % 4) * 2 + (little ? 1 : 0)];
        rows.push(hi.toString(16) + ":" + lo.toString(16) + (nativeHi === hi && nativeLo === lo ? "" : "!"));
        r.push(dv.getFloat64((i % 4) * 8, little) === vals[i] || vals[i] !== vals[i]);
    }
    r.push(rows.join(" "));
    var x = 0;
    for (var i = 0; i < 20; i++) {
        dv.setFloat32(i % 4 * 4, i * 1.1, little);
        x += f32[i % 4] === Math.fround(i * 1.1) ? 1 : 100;
    }
    r.push(x);
    dv.setUint16(0, 0xabcd, false);
    r.push(u16[0] === (little ? 0xcdab : 0xabcd), dv.getUint16(0, false), dv.getUint8(0) + dv.getUint8(1));
    f64[0] = -2;
    r.push(dv.getUint32(little ? 4 : 0, little).toString(16), dv.getUint32(little ? 0 : 4, little));
    dv.setUint32(0, 0x3ff00000, false);
    dv.setUint32(4, 0, false);
    r.push(dv.getFloat64(0, false), little || f64[0] === 1);
    var f64b = new Float64Array(new Float32Array([1.5, 2.5]).buffer.byteLength / 8);
    r.push(f64b.length, Float64Array.BYTES_PER_ELEMENT, Int16Array.BYTES_PER_ELEMENT, BigInt64Array.BYTES_PER_ELEMENT);
    return r;
}
var hot = 60;
