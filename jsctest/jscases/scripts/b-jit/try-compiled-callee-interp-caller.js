var hot = 300;

function thrower(i) {
    if (i % 3 === 0)
        throw new TypeError("t" + i);
    return i;
}

function middle(i) {
    return thrower(i) + 1;
}

function test() {
    var s = 0, e = 0;
    for (var i = 0; i < 60; i++) {
        try {
            s += middle(i);
        } catch (x) {
            e += x instanceof TypeError ? 1 : 1000;
        }
    }
    var once = 0;
    try {
        for (var i = 0; i < 30; i++)
            once += thrower(i + 1) * 2;
    } catch (x) {
        once = -once;
    }
    return [s, e, once];
}
