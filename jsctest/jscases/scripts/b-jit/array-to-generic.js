var hot = 300;

function sum(a) {
    var s = 0;
    for (var i = 0; i < a.length; i++)
        s += a[i];
    return s;
}

function test() {
    var a = [1, 2, 3, 4, 5, 6];
    var out = [];
    for (var i = 0; i < 40; i++) {
        if (i === 20)
            a[2] = "x";
        if (i === 30)
            a[4] = { valueOf: function () { return 100; } };
        out.push(sum(a));
    }
    return [out[0], out[19], out[20], out[30], out[39]];
}
