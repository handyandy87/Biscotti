var hot = 200;

function getX(o) {
    return o.x;
}

function test() {
    var objs = [];
    for (var k = 0; k < 12; k++) {
        var o = {};
        for (var j = 0; j < k; j++)
            o["p" + j] = j;
        o.x = k * 3;
        objs.push(o);
    }
    var s = 0;
    for (var i = 0; i < 120; i++)
        s += getX(objs[i % 12]);
    return [s, getX(objs[11]), getX(objs[0])];
}
