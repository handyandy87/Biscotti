var hot = 300;

function get(a, i) {
    return a[i];
}

function test() {
    var a = [10, 20, 30];
    var out = [];
    var und = 0;
    for (var i = -3; i < 60; i++) {
        var v = get(a, i);
        if (v === undefined)
            und++;
        if (i < 5 || i > 57)
            out.push(v);
    }
    a[-1] = "neg";
    a["1.5"] = "frac";
    return [und, out, get(a, -1), get(a, 1.5), get(a, "2"), get(a, 4294967295), get(a, 2147483648)];
}
