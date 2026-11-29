var hot = 300;

function test() {
    var s = "";
    var d = 0;
    var vals = [1, 0.5, -0, 1e21, 1e-7, NaN, 123456789012, -1.5, 0.1 + 0.2, 100];
    for (var i = 0; i < 70; i++) {
        s += vals[i % vals.length] + ",";
        d += (s + i).length;
    }
    var u = "";
    for (var i = 0; i < 30; i++)
        u += i + 0.5;
    return [d, s.length, s.slice(0, 60), u];
}
