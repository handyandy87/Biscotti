var hot = 100;

async function leaf(x) {
    return x * 2;
}

async function mid(x) {
    var a = await leaf(x);
    var b = await leaf(a);
    return a + b;
}

async function test() {
    var s = 0;
    for (var i = 0; i < 30; i++)
        s += await mid(i);
    var all = await Promise.all([mid(1), mid(2), leaf(3)]);
    var err = "";
    try {
        await (async function () { throw new RangeError("x"); })();
    } catch (e) {
        err = e.constructor.name;
    }
    return [s, all, err];
}
