var hot = 300;

function read(o) {
    return o.v;
}

function test() {
    var a = { v: "a" };
    var b = Object.create(a);
    var c = Object.create(b);
    var d = Object.create(c);
    var out = [];
    for (var i = 0; i < 70; i++) {
        if (i === 20)
            c.v = "c";
        if (i === 35)
            b.v = "b";
        if (i === 45)
            delete c.v;
        if (i === 55)
            d.v = "d";
        out.push(read(d));
    }
    var seen = [];
    for (var i = 0; i < out.length; i++)
        if (i === 0 || out[i] !== out[i - 1])
            seen.push(i + ":" + out[i]);
    return seen;
}
