function test() {
    var r = [];
    var vals = [0.1, 0.5, 1 / 3, 16777217, 16777219, 1e38, 3.4028235e38, 3.4028236e38, 3.5e38, 1e-45, 7e-46, 1.5e-45, -0.1, 1.0000001, 1.00000006, 123456789, 2 ** 24 + 1, 8388609.5, 0.3, 4.35, 1e-40];
    var f = new Float32Array(1);
    var bad = 0;
    var out = [];
    for (var i = 0; i < vals.length; i++) {
        f[0] = vals[i];
        if (f[0] !== Math.fround(vals[i]))
            bad++;
        out.push(Math.fround(vals[i]));
    }
    r.push(bad, out.join());
    r.push(Math.fround(5.5), Math.fround(5.05), Math.fround(NaN), Math.fround(Infinity), Object.is(Math.fround(-0), -0), Math.fround(2 ** 128), Math.fround(-(2 ** 128)), Math.fround(1.0000001192092896), Math.fround("3.3"), Math.fround(), Math.fround(1e-46));
    var acc = 0;
    for (var i = 0; i < 100; i++)
        acc = Math.fround(acc + Math.fround(i * 0.1));
    r.push(acc, acc === 495.0000305175781 || acc);
    var s = Math.fround(0);
    for (var i = 0; i < 1000; i++)
        s = Math.fround(s + 0.1);
    r.push(s, s * 2, Math.fround(s * s));
    var arr = new Float32Array(4);
    arr[0] = 0.1;
    arr[1] = arr[0] * 3;
    arr[2] = arr[0] + arr[1];
    arr[3] = arr[2] / 7;
    r.push(Array.from(arr).join(), arr[0] + 0 === 0.10000000149011612, arr[1] === Math.fround(arr[0] * 3), arr[1] === arr[0] * 3);
    r.push(Math.fround(16777216 + 1) === 16777216, Math.fround(16777216 + 3) === 16777220, Math.fround(0.1) === 0.1, Math.fround(0.5) === 0.5);
    return r;
}
var hot = 60;
