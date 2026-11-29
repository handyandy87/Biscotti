var hot = 50;

// Every typed array, float or integer, and every way into one, has to use the same byte order,
// whichever it is. The values here come out the same in either order.
function test() {
    var r = [];
    var probe = new Uint16Array([0x0102]);
    var little = new Uint8Array(probe.buffer)[0] === 2;
    r.push(new DataView(probe.buffer).getUint16(0, little));

    var f64 = new Float64Array([1, -2.5]);
    var b64 = new Uint8Array(f64.buffer);
    var i32 = new Int32Array(f64.buffer);
    r.push(b64[little ? 7 : 0], b64[little ? 6 : 1], i32[little ? 1 : 0], i32[little ? 0 : 1], new DataView(f64.buffer).getFloat64(8, little));
    var f32 = new Float32Array([1, -0]);
    var b32 = new Uint8Array(f32.buffer);
    var u32 = new Uint32Array(f32.buffer);
    r.push(b32[little ? 3 : 0], b32[little ? 2 : 1], u32[0].toString(16), u32[1].toString(16), new DataView(f32.buffer).getFloat32(0, little));
    var dv = new DataView(new ArrayBuffer(8));
    dv.setFloat64(0, 0.1, little);
    r.push(new Float64Array(dv.buffer)[0], new Uint32Array(dv.buffer)[little ? 1 : 0].toString(16));
    dv.setFloat32(0, 1.5, little);
    r.push(new Float32Array(dv.buffer)[0]);

    // Each way of storing an element puts the same bytes in the buffer.
    var a = new Uint16Array(6);
    a[0] = 0x0102;
    a.set([0x0102], 1);
    a.set(new Float64Array([0x0102]), 2);
    a.set(new Int32Array([0x0102]), 3);
    a.fill(0x0102, 4, 5);
    a[5] = 258.5;
    var view = new DataView(a.buffer);
    var stored = [];
    for (var i = 0; i < a.length; i++)
        stored.push(view.getUint16(i * 2, little));
    r.push(stored.join());
    var w = new Int32Array([0x01020304]);
    r.push(new DataView(w.buffer).getInt32(0, little), Int32Array.from([0x01020304])[0], Int32Array.of(0x01020304)[0], new Int32Array(new Float64Array([0x01020304]))[0]);

    // Each way of reading one gives the same value.
    var b = new Int32Array([0x01020304, -2]);
    r.push(b[0], b.at(0), b.join(), b.indexOf(0x01020304), b.includes(-2), b.lastIndexOf(-2), Array.from(b).join(), b.slice(0, 1)[0], b.subarray(1)[0], b.map(function (x) { return x + 1; }).join(), b.reduce(function (s, x) { return s + x; }, 0), b.toString(), JSON.stringify(b));
    var s16 = new Int16Array([300, -300, 5]);
    s16.sort();
    r.push(s16.join(), s16.reverse().join(), s16.filter(function (x) { return x > 0; }).join(), Array.prototype.slice.call(s16).join());
    var big = new BigInt64Array([1n, 2n, -3n]);
    r.push(big.map(function (x) { return x * x; }).join(), big.join(), big.indexOf(2n), big.includes(-3n), new DataView(big.buffer).getBigInt64(8, little), BigInt64Array.from(big)[2]);
    var f = new Float32Array([NaN, 1.5, -0]);
    r.push(f.includes(NaN), f.indexOf(1.5), f.includes(0), f.join(), Object.is(f[2], -0));
    var sorted = new Float64Array([3, -0, NaN, -1, 0]).sort();
    r.push(Array.from(sorted).map(function (x) { return Object.is(x, -0) ? "-0" : String(x); }).join());
    var c = new Uint8Array(new Uint32Array([0x01020304, 0x05060708]).buffer).slice(0, 4);
    var sum = 0;
    for (var j = 0; j < c.length; j++)
        sum += c[j];
    r.push(sum);
    return r;
}
