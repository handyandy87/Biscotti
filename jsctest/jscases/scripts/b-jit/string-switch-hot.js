var hot = 300;

function f(s) {
    switch (s) {
    case "alpha": return 1;
    case "beta": return 2;
    case "gamma": return 3;
    case "": return 4;
    case "delta": return 5;
    case "epsilon": return 6;
    default: return 0;
    }
}

function test() {
    var keys = ["alpha", "beta", "gamma", "", "delta", "epsilon", "zeta", "alph", "alphaa", "be" + "ta", "gam" + "ma"];
    var s = 0, out = [];
    for (var i = 0; i < 88; i++) {
        var v = f(keys[i % keys.length]);
        s += v * (i % 5 + 1);
        if (i < keys.length)
            out.push(v);
    }
    return [s, out.join(""), f(String(123)), f(new String("alpha").valueOf())];
}
