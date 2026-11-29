var hot = 300;

function getA(o) {
    return o.a;
}

function test() {
    var o = { a: 1, b: 2 };
    var out = [];
    for (var i = 0; i < 80; i++) {
        if (i === 30)
            o.c = 3;
        if (i === 40)
            delete o.b;
        if (i === 50)
            o = { b: 0, a: 50 };
        if (i === 60)
            Object.defineProperty(o, "a", { value: 60, writable: true, enumerable: false, configurable: true });
        if (i === 70)
            o.a = 70;
        out.push(getA(o));
    }
    var s = 0;
    for (var i = 0; i < out.length; i++)
        s += out[i] * (i + 1);
    return [s, out[29], out[30], out[50], out[60], out[79]];
}
