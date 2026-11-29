var hot = 300;

function sum(a) {
    var s = 0;
    for (var i = 0; i < a.length; i++)
        s += a[i];
    return s;
}

function test() {
    var a = [1, 2, 3, 4];
    var calls = 0;
    var out = [];
    for (var i = 0; i < 40; i++) {
        if (i === 20)
            Object.defineProperty(a, 2, { get: function () { calls++; return 100; }, configurable: true });
        out.push(sum(a));
    }
    return [out[19], out[20], out[39], calls];
}
