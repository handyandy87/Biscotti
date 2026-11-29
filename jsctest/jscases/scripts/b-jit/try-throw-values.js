var hot = 300;

function test() {
    var vals = [1, "s", null, undefined, { a: 1 }, [1, 2], NaN, -0, 0.5, true];
    var s = [];
    var n = 0;
    for (var i = 0; i < 80; i++) {
        var v = vals[i % vals.length];
        try {
            throw v;
        } catch (e) {
            if (i < 10)
                s.push(Object.is(e, v) ? typeof e : "BAD");
            n += e === v || (e !== e && v !== v) ? 1 : 0;
        }
    }
    return [n, s.join()];
}
