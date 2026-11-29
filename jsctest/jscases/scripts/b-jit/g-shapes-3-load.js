var hot = 100;

var makers = [
    function () { return { c: 0, g: 1, z: 2, v: 3 }; },
    function () { return { c: 1, z: 2, e: 3, x: 4, v: 5 }; },
    function () { return { c: 2, e: 3, d: 4, z: 5, x: 6, v: 7 }; }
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
