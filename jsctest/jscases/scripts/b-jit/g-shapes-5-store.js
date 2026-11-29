var hot = 100;

var makers = [
    function () { return { y: 0, f: 1, d: 2, v: 3 }; },
    function () { return { d: 1, e: 2, h: 3, z: 4, v: 5 }; },
    function () { return { c: 2, y: 3, w: 4, a: 5, b: 6, v: 7 }; },
    function () { return { x: 3, h: 4, z: 5, y: 6, e: 7, c: 8, v: 9 }; },
    function () { return { z: 4, d: 5, b: 6, v: 7 }; }
];

function write(o, k) {
    o.v = k;
    o.extra = k * 2;
}

function test() {
    var objects = [];
    for (var i = 0; i < 60; i++)
        objects.push(makers[i % makers.length]());
    for (var round = 0; round < 5; round++) {
        for (var j = 0; j < objects.length; j++)
            write(objects[j], j + round);
    }
    var sum = 0;
    for (var k = 0; k < objects.length; k++)
        sum += objects[k].v * 3 + objects[k].extra + Object.keys(objects[k]).length;
    return sum;
}
