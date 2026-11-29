var hot = 300;

function write(o, v) {
    o.v = v;
}

function test() {
    var log = [];
    var o = {};
    Object.defineProperty(o, "v", { set: function (x) { log.push("a" + x); }, configurable: true });
    for (var i = 0; i < 60; i++) {
        if (i === 20)
            Object.defineProperty(o, "v", { set: function (x) { log.push("b" + x); }, configurable: true });
        if (i === 40)
            Object.defineProperty(o, "v", { value: 0, writable: true, configurable: true });
        write(o, i);
    }
    return [log.length, log.slice(0, 3).join(), log.slice(20).join(), o.v];
}
