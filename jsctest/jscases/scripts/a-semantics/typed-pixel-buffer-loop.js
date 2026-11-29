function test() {
    var r = [];
    var w = 16, h = 8;
    var px = new Uint8ClampedArray(w * h * 4);
    for (var y = 0; y < h; y++)
        for (var x = 0; x < w; x++) {
            var o = (y * w + x) * 4;
            px[o] = x * 17;
            px[o + 1] = y * 36;
            px[o + 2] = (x ^ y) * 20;
            px[o + 3] = 255;
        }
    var sum = 0;
    for (var i = 0; i < px.length; i++)
        sum += px[i];
    r.push(sum, px[0], px[4], px[w * 4 * 3 + 8]);
    for (var i = 0; i < px.length; i += 4) {
        px[i] = px[i] * 1.5;
        px[i + 1] = px[i + 1] - 50;
        px[i + 2] = px[i + 2] + 200;
    }
    var s2 = 0;
    for (var i = 0; i < px.length; i++)
        s2 = (s2 * 31 + px[i]) | 0;
    r.push(s2);
    var gray = new Uint8Array(w * h);
    for (var i = 0; i < gray.length; i++)
        gray[i] = (px[i * 4] * 77 + px[i * 4 + 1] * 150 + px[i * 4 + 2] * 29) >> 8;
    r.push(Array.from(gray.subarray(0, 12)).join(), Math.max.apply(null, gray), gray.indexOf(0));
    var f32 = new Float32Array(64);
    for (var i = 0; i < 64; i++)
        f32[i] = Math.fround(Math.sqrt(i) * 1.1);
    var dot = 0;
    for (var i = 0; i < 64; i++)
        dot += f32[i] * f32[63 - i];
    r.push(dot, f32[63], f32[2]);
    var i16 = new Int16Array(40);
    var acc = 0;
    for (var i = 0; i < 40; i++) {
        i16[i] = i * 1000 - 20000;
        i16[i] += 30000;
        acc += i16[i];
    }
    r.push(acc, i16[0], i16[39]);
    var u32 = new Uint32Array(20);
    for (var i = 0; i < 20; i++)
        u32[i] = 0xfffffff0 + i * 3;
    var u32sum = 0;
    for (var i = 0; i < 20; i++)
        u32sum += u32[i];
    r.push(u32sum, u32[10], u32[19], u32[5] >> 1, u32[5] >>> 1, u32[5] | 0);
    var f64 = new Float64Array(50);
    for (var i = 0; i < 50; i++)
        f64[i] = i * 0.1;
    var run = 0;
    for (var i = 0; i < 50; i++)
        run += f64[i];
    r.push(run, f64[49], f64[3] === 0.30000000000000004);
    var i8 = new Int8Array(300);
    for (var i = 0; i < 300; i++)
        i8[i] = i;
    var c = 0;
    for (var i = 0; i < 300; i++)
        c += i8[i];
    r.push(c, i8[128], i8[255], i8[256]);
    var m = new Float64Array(9);
    var a = new Float64Array([1, 2, 3, 4, 5, 6, 7, 8, 9]), b = new Float64Array([9, 8, 7, 6, 5, 4, 3, 2, 1]);
    for (var i = 0; i < 3; i++)
        for (var j = 0; j < 3; j++)
            for (var k = 0; k < 3; k++)
                m[i * 3 + j] += a[i * 3 + k] * b[k * 3 + j];
    r.push(Array.from(m).join());
    var ring = new Int32Array(8);
    var head = 0;
    for (var i = 0; i < 100; i++) {
        ring[head] += i;
        head = (head + 3) & 7;
    }
    r.push(Array.from(ring).join());
    var shared = new ArrayBuffer(16);
    var vi = new Int32Array(shared), vu = new Uint32Array(shared), vb = new Uint8Array(shared);
    vi[0] = -1;
    vi[1] = 0x7fffffff;
    var little = new Uint8Array(new Uint16Array([1]).buffer)[0] === 1;
    r.push(vu[0], vu[1], vi[1] + 1, vb[0], vb[3], vb[little ? 4 : 7], vb[little ? 7 : 4]);
    return r;
}
var hot = 40;
