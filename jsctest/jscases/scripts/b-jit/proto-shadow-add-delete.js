var hot = 300;

function read(o) {
    return o.foo;
}

function test() {
    var proto = { foo: "proto" };
    var o = Object.create(proto);
    var out = [];
    for (var i = 0; i < 80; i++) {
        if (i === 25)
            o.foo = "own";
        if (i === 40)
            delete o.foo;
        if (i === 55)
            delete proto.foo;
        if (i === 65)
            proto.foo = "again";
        out.push(read(o));
    }
    var seen = [];
    for (var i = 0; i < out.length; i++)
        if (i === 0 || out[i] !== out[i - 1])
            seen.push(i + ":" + out[i]);
    return seen;
}
