var hot = 300;

function add(a, b, c) {
    return (this && this.base || 0) + (a | 0) + (b | 0) * 10 + (c | 0) * 100;
}

function test() {
    var obj = { base: 1000 };
    var bound = add.bind(obj, 1);
    var bound2 = bound.bind(null, 2);
    var r = [];
    var sum = 0;
    for (var i = 0; i < 60; i++) {
        var a = add.call(obj, i, 1, 2);
        var b = add.apply(obj, [i, 1, 2]);
        var c = bound(i, 3);
        var d = bound2(i);
        var e = add.apply(obj, [i]);
        sum += a + b + c + d + e;
        if (i % 20 === 0)
            r.push(a, b, c, d, e);
    }
    return [sum, r.join()];
}
