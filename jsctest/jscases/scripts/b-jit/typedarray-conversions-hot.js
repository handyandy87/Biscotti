var hot = 200;

function test() {
    var i8 = new Int8Array(4), u8 = new Uint8Array(4), c8 = new Uint8ClampedArray(4);
    var i16 = new Int16Array(4), u32 = new Uint32Array(4), f32 = new Float32Array(4);
    var vals = [0, 1.5, -1.5, 127, 128, 255, 256, 300, -129, 65537, 1e10, -1e10, NaN, Infinity, 0.1, 2.5, 3.5, -0];
    var s = 0;
    var snap = [];
    for (var i = 0; i < 90; i++) {
        var v = vals[i % vals.length];
        var k = i & 3;
        i8[k] = v; u8[k] = v; c8[k] = v; i16[k] = v; u32[k] = v; f32[k] = v;
        s += i8[k] + u8[k] + c8[k] + i16[k] + (u32[k] % 1000) + (f32[k] === f32[k] ? f32[k] % 7 : 0);
        if (i >= 72)
            snap.push(i8[k] + "," + u8[k] + "," + c8[k] + "," + i16[k] + "," + u32[k] + "," + f32[k]);
    }
    return [s, snap.slice(0, 6)];
}
