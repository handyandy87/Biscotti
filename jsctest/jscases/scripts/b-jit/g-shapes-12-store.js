var hot = 100;

var makers = [
    function () { return { b: 0, a: 1, e: 2, v: 3 }; },
    function () { return { a: 1, f: 2, d: 3, z: 4, v: 5 }; },
    function () { return { f: 2, c: 3, z: 4, g: 5, b: 6, v: 7 }; },
    function () { return { z: 3, f: 4, w: 5, d: 6, b: 7, h: 8, v: 9 }; },
    function () { return { c: 4, a: 5, w: 6, v: 7 }; },
    function () { return { x: 5, h: 6, b: 7, f: 8, v: 9 }; },
    function () { return { a: 6, c: 7, g: 8, b: 9, d: 10, v: 11 }; },
    function () { return { g: 7, c: 8, z: 9, e: 10, b: 11, f: 12, v: 13 }; },
    function () { return { d: 8, b: 9, f: 10, v: 11 }; },
    function () { return { z: 9, f: 10, x: 11, e: 12, v: 13 }; },
    function () { return { e: 10, f: 11, g: 12, b: 13, h: 14, v: 15 }; },
    function () { return { x: 11, c: 12, h: 13, z: 14, f: 15, g: 16, v: 17 }; }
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
