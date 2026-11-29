var hot = 50;

var values = [370.4650849740665, 413.00407488670385, 531.6217095557361, -908.9868787078, -262.1332854814151, -446.2029951227902, 0.1, -0, NaN, Infinity, 65504, 65520, 6.1e-5, 5.9e-8, 2.98e-8, 1.5, 2.5, -2.5];

function test() {
    var a = new Float16Array(values.length);
    for (var i = 0; i < values.length; i++)
        a[i] = values[i];
    var r = [];
    for (var j = 0; j < a.length; j++)
        r.push(a[j]);
    var u = new Uint16Array(a.buffer);
    r.push(Array.from(u).join(","));
    var view = new DataView(a.buffer);
    r.push(view.getFloat16(0, true), view.getFloat16(0, false));
    view.setFloat16(2, 1.337, true);
    r.push(u[1], a[1]);
    r.push(Array.from(a.slice().sort()).join(","));
    r.push(Array.from(a.toSorted()).join(","));
    r.push(Math.f16round(1.337), Math.f16round(65520), Math.f16round(1e-8));
    r.push(Array.from(new Float16Array(new Float32Array([1.1, 2.2, 1e6]))).join(","));
    return r;
}
