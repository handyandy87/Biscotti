var hot = 50;

function clone(v) {
    if (typeof structuredClone === "function")
        return structuredClone(v);
    return v.slice(0);
}

function test() {
    var buf = new ArrayBuffer(16);
    var bytes = new Uint8Array(buf);
    for (var i = 0; i < bytes.length; i++)
        bytes[i] = (i * 37 + 11) & 255;
    var r = [];
    var copy = clone(buf);
    r.push(copy !== buf, copy.byteLength);
    var u8 = new Uint8Array(copy);
    var u16 = new Uint16Array(copy);
    var f32 = new Float32Array(copy);
    r.push(Array.from(u8).join("."));
    r.push(Array.from(u16).join("."));
    r.push(Array.from(f32).map(function (x) { return Object.is(x, NaN) ? "NaN" : x; }).join("."));
    u16[0] = 0xbeef;
    r.push(u8[0], u8[1], bytes[0], buf.byteLength);
    f32[3] = 1.5;
    r.push(Array.from(u8.subarray(12)).join("."));
    var again = clone(copy);
    r.push(Array.from(new Uint16Array(again, 4, 2)).join("."));
    return r;
}
