var hot = 300;

function test() {
    var a = new Int32Array(8);
    var s = 0, und = 0;
    for (var i = -4; i < 40; i++) {
        a[i] = i * 3;
        var v = a[i];
        if (v === undefined)
            und++;
        else
            s += v;
    }
    a[1.5] = 7;
    return [s, und, a.length, a[1.5], Object.keys(a).length, a[8]];
}
