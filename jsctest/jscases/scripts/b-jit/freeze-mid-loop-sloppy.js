var hot = 300;

function set(o, v) {
    o.x = v;
    o.y = v;
}

function test() {
    var o = { x: 0 };
    var out = [];
    for (var i = 0; i < 60; i++) {
        if (i === 30)
            Object.freeze(o);
        set(o, i);
        if (i === 29 || i === 59)
            out.push(o.x, o.y);
    }
    return [out, Object.isFrozen(o), Object.keys(o).join()];
}
