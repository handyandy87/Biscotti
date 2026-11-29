var hot = 300;

function test() {
    var vals = [1, 1.5, "1", "1.5", "a", "", null, undefined, true, NaN, -0, 0, "0", [], [1], "10", 10, 2];
    var s = 0;
    var cmp = [];
    for (var i = 0; i < vals.length; i++) {
        for (var j = 0; j < vals.length; j++) {
            var a = vals[i], b = vals[j];
            var bits = (a < b ? 1 : 0) | (a <= b ? 2 : 0) | (a > b ? 4 : 0) | (a >= b ? 8 : 0) | (a == b ? 16 : 0) | (a === b ? 32 : 0);
            s += bits * (i + 1);
            if (i === 3)
                cmp.push(bits);
        }
    }
    var t = 0;
    for (var i = 0; i < 60; i++)
        t += (i < 30.5 ? 1 : 0) + (i > "29" ? 2 : 0) + (i == "30" ? 4 : 0);
    return [s, t, cmp.join()];
}
