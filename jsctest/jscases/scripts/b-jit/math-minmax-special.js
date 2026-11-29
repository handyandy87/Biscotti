var hot = 300;

function test() {
    var vals = [-0, 0, NaN, 1, -1, Infinity, -Infinity, 2147483647, 0.5];
    var out = [];
    var s = 0;
    for (var i = 0; i < 90; i++) {
        var a = vals[i % 9], b = vals[(i * 7 + 3) % 9];
        var mx = Math.max(a, b), mn = Math.min(a, b);
        s += (mx === mx ? mx % 1000 : 1) + (mn === mn ? mn % 1000 : 2);
        if (i < 18)
            out.push(Object.is(mx, -0) ? "-0" : String(mx), Object.is(mn, -0) ? "-0" : String(mn));
    }
    return [s, out.join(), Math.max(), Math.min(), Math.max(1, 2, 3, NaN), Object.is(Math.max(-0, 0), 0), Object.is(Math.min(0, -0), -0)];
}
