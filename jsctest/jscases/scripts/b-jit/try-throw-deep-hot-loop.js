var hot = 300;

function deep(n, i) {
    if (n === 0) {
        if (i % 7 === 0)
            throw new Error("e" + i);
        return i;
    }
    return deep(n - 1, i) + 1;
}

function test() {
    var s = 0, errs = [];
    for (var i = 0; i < 60; i++) {
        try {
            s += deep(10, i);
        } catch (e) {
            errs.push(e.message);
        }
    }
    return [s, errs.length, errs.slice(0, 3).join(), errs[errs.length - 1]];
}
