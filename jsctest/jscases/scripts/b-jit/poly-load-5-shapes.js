var hot = 300;

function getX(o) {
    return o.x;
}

function test() {
    var objs = [{ x: 1 }, { a: 0, x: 2 }, { a: 0, b: 0, x: 3 }, { x: 4, c: 0 }, { b: 0, x: 5, a: 0 }];
    var s = 0;
    for (var i = 0; i < 100; i++)
        s += getX(objs[i % 5]) * (i % 7);
    var t = 0;
    for (var i = 0; i < 100; i++)
        t += getX(objs[(i * 3) % 5]);
    return [s, t];
}
