var hot = 3;

function warm(n) {
    return n * 2 + 1;
}

function deep(n) {
    var a = warm(n);
    return deep(n + 1) + a;
}

function test() {
    var s = 0;
    for (var i = 0; i < 100; i++)
        s += warm(i);
    var caught = false;
    try {
        deep(0);
    } catch (e) {
        caught = e instanceof RangeError;
    }
    for (var i = 0; i < 100; i++)
        s += warm(i);
    return [s, caught];
}
