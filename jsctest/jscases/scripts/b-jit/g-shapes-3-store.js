var hot = 100;

var makers = [
    function () { return { c: 0, g: 1, z: 2, v: 3 }; },
    function () { return { c: 1, z: 2, e: 3, x: 4, v: 5 }; },
    function () { return { c: 2, e: 3, d: 4, z: 5, x: 6, v: 7 }; }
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
