function test() {
    var r = [];
    var kinds = [Int8Array, Uint8Array, Uint8ClampedArray, Int16Array, Uint16Array, Int32Array, Uint32Array, Float32Array, Float64Array];
    var vals = [0, 1, -1, 127, 128, 255, 256, -129, 32767, 32768, 65535, 65536, 2147483647, 2147483648, 4294967295, 4294967296, -2147483649, 1.5, 2.5, -1.5, 254.5, 255.5, 0.5, -0.5, 1e10, NaN, Infinity, -Infinity, 3.99, -0, "12", true, null, undefined];
    for (var k = 0; k < kinds.length; k++) {
        var a = new kinds[k](vals.length);
        for (var i = 0; i < vals.length; i++)
            a[i] = vals[i];
        var out = [];
        for (var i = 0; i < a.length; i++)
            out.push(Object.is(a[i], -0) ? "-0" : a[i]);
        r.push(out.join());
    }
    var f = Float32Array.of(16777217, 0.1, 1e40, -1e-50, 3.4028235677973366e38, 3.4028236692093846e38, 1.401298464324817e-45, 7e-46);
    r.push(Array.from(f).join());
    var u8 = new Uint8Array([300, -1, 3.7]);
    var c8 = new Uint8ClampedArray([300, -1, 3.7, 0.5, 1.5, 2.5, NaN]);
    r.push(u8.join(), c8.join());
    var i32 = new Int32Array(1);
    var s = 0;
    for (var i = 0; i < 100; i++) {
        i32[0] += 0x7fffffff;
        s ^= i32[0];
    }
    r.push(s, i32[0]);
    var i8 = new Int8Array(2);
    i8[0] = 100;
    for (var i = 0; i < 5; i++)
        i8[0] += 50;
    r.push(i8[0], i8[5], i8.length, i8[-1]);
    return r;
}
var hot = 60;
