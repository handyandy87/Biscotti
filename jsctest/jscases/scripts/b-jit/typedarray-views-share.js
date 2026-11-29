var hot = 300;

function test() {
    var buf = new ArrayBuffer(16);
    var u8 = new Uint8Array(buf);
    var u16 = new Uint16Array(buf);
    var dv = new DataView(buf);
    var s = 0;
    for (var i = 0; i < 80; i++) {
        dv.setUint16((i & 3) * 2, 0x1234 + i, true);
        s += u8[(i & 3) * 2] + u8[(i & 3) * 2 + 1] * 256;
        dv.setInt32(8, i * 100000, true);
        s += dv.getInt32(8, true) & 0xffff;
        dv.setFloat32(12, i + 0.5, true);
        s += dv.getFloat32(12, true);
    }
    return [s, dv.getUint16(0, true), dv.getUint16(0, false), u16.length];
}
