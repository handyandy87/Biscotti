var hot = 100;

var makers = [
    function () { return { y: 0, f: 1, d: 2, v: 3 }; },
    function () { return { d: 1, e: 2, h: 3, z: 4, v: 5 }; },
    function () { return { c: 2, y: 3, w: 4, a: 5, b: 6, v: 7 }; },
    function () { return { x: 3, h: 4, z: 5, y: 6, e: 7, c: 8, v: 9 }; },
    function () { return { z: 4, d: 5, b: 6, v: 7 }; }
];

function read(o) {
    return o.v + (o.a === undefined ? 0 : o.a);
}

function test() {
    var objects = [];
    for (var i = 0; i < 60; i++)
        objects.push(makers[i % makers.length]());
    var sum = 0;
    for (var round = 0; round < 5; round++) {
        for (var j = 0; j < objects.length; j++)
            sum += read(objects[j]);
    }
    return sum;
}
