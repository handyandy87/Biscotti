function test() {
    var r = [];
    var buf = new ArrayBuffer(16);
    var dv = new DataView(buf);
    for (var le = 0; le < 2; le++) {
        var little = le === 1;
        dv.setInt8(0, -2);
        dv.setUint8(1, 250);
        dv.setInt16(2, -12345, little);
        dv.setUint16(4, 54321, little);
        dv.setInt32(6, -123456789, little);
        dv.setUint32(10, 4000000000, little);
        var row = [dv.getInt8(0), dv.getUint8(1), dv.getInt16(2, little), dv.getUint16(4, little), dv.getInt32(6, little), dv.getUint32(10, little)];
        var raw = [];
        for (var i = 0; i < 14; i++)
            raw.push(dv.getUint8(i));
        r.push(row.join(), raw.join());
        row = [dv.getUint16(2, little), dv.getInt16(4, little), dv.getUint32(6, little), dv.getInt32(10, little), dv.getUint16(2, !little), dv.getInt32(6, !little)];
        r.push(row.join());
    }
    for (var le = 0; le < 2; le++) {
        var little = le === 1;
        dv.setFloat32(0, 1.1, little);
        dv.setFloat64(4, -2.5e-10, little);
        r.push(dv.getFloat32(0, little), dv.getFloat64(4, little), dv.getUint8(0) + "," + dv.getUint8(3) + "," + dv.getUint8(4) + "," + dv.getUint8(11));
        dv.setFloat64(8, NaN, little);
        dv.setFloat32(0, -0, little);
        r.push(dv.getFloat64(8, little), Object.is(dv.getFloat32(0, little), -0), dv.getUint8(little ? 3 : 0));
        dv.setBigInt64(0, -5n, little);
        dv.setBigUint64(8, 2n ** 64n - 2n, little);
        r.push(dv.getBigInt64(0, little), dv.getBigUint64(8, little), dv.getBigInt64(8, little), dv.getBigUint64(0, little), dv.getUint8(little ? 0 : 7));
    }
    dv.setUint32(0, 0x01020304);
    r.push(dv.getUint8(0), dv.getUint16(0), dv.getUint16(0, true), dv.getUint32(0, true), dv.getInt8(3));
    dv.setInt16(0, 70000, true);
    dv.setUint8(2, 300);
    dv.setInt8(3, 200);
    r.push(dv.getUint16(0, true), dv.getUint8(2), dv.getInt8(3));
    try { dv.getInt32(14); } catch (e) { r.push(e.constructor.name); }
    try { dv.setUint8(16, 1); } catch (e) { r.push(e.constructor.name); }
    try { dv.getUint8(-1); } catch (e) { r.push(e.constructor.name); }
    var part = new DataView(buf, 4, 8);
    r.push(part.byteLength, part.byteOffset, part.getUint8(0) === dv.getUint8(4));
    try { part.getUint32(5); } catch (e) { r.push(e.constructor.name); }
    return r;
}
var hot = 50;
