var hot = 300;

function write(o, v) {
    o.v = v;
}

function test() {
    var seen = [];
    var proto = {};
    Object.defineProperty(proto, "v", { set: function (x) { seen.push(x); }, configurable: true });
    var o = Object.create(proto);
    for (var i = 0; i < 50; i++) {
        if (i === 30)
            Object.defineProperty(proto, "v", { value: 0, writable: true, configurable: true });
        write(o, i);
    }
    return [seen.length, seen[29], Object.keys(o).join(), o.v, proto.v];
}
