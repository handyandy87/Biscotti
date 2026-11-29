var hot = 30;

var values = [0, 1, -1, 2, -2, 0.5, -0, NaN, Infinity, -Infinity, 3, 10, -3, "2", null, true];

function op(a, b) {
    return a ** b;
}

function test() {
    var r = [];
    for (var i = 0; i < values.length; i++) {
        for (var j = 0; j < values.length; j++)
            r.push(op(values[i], values[j]));
    }
    return r;
}
