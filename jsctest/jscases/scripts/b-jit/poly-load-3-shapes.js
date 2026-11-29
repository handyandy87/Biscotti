var hot = 300;

function getX(o) {
    return o.x;
}

function test() {
    var objs = [{ x: 1, y: 2 }, { y: 2, x: 3 }, { z: 0, y: 2, x: 5 }];
    var s = 0;
    var early = [], late = [];
    for (var i = 0; i < 90; i++) {
        var v = getX(objs[i % 3]);
        s += v;
        if (i < 6)
            early.push(v);
        if (i >= 84)
            late.push(v);
    }
    return [s, early.join() === late.join(), early.join()];
}
