var hot = 200;

function setX(o, v) {
    o.x = v;
}

function test() {
    var objs = [{ x: 0 }, { y: 0, x: 0 }, { z: 0, y: 0, x: 0 }, {}, { a: 1, b: 2, c: 3, d: 4, x: 0 }];
    for (var i = 0; i < 100; i++)
        setX(objs[i % 5], i);
    return objs.map(function (o) { return o.x + ":" + Object.keys(o).length; }).join();
}
