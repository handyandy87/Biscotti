var hot = 300;

function read(o) {
    return o.m();
}

function test() {
    var p1 = { m: function () { return 1; } };
    var p2 = { m: function () { return 2; } };
    var p3 = Object.create(p1);
    p3.m = function () { return 3 + p1.m(); };
    var o = Object.create(p1);
    var out = [];
    for (var i = 0; i < 80; i++) {
        if (i === 25)
            Object.setPrototypeOf(o, p2);
        if (i === 45)
            o.__proto__ = p3;
        if (i === 60)
            Object.setPrototypeOf(o, p1);
        out.push(read(o));
    }
    var seen = [];
    for (var i = 0; i < out.length; i++)
        if (i === 0 || out[i] !== out[i - 1])
            seen.push(i + ":" + out[i]);
    return seen;
}
