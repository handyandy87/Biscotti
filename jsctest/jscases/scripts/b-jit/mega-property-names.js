var hot = 100;

function test() {
    var objs = [];
    for (var k = 0; k < 20; k++) {
        var o = {};
        o["a" + k] = k;
        o.v = k;
        o["b" + (k % 3)] = 1;
        objs.push(o);
    }
    var s = 0;
    for (var i = 0; i < 200; i++) {
        var o = objs[i % 20];
        s += o.v;
        o.v = o.v + 1;
    }
    return [s, objs[0].v, objs[19].v];
}
