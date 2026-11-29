var hot = 300;

function test() {
    var orig = Array.prototype.indexOf;
    var out = [];
    try {
        var a = [1, 2, 3];
        for (var i = 0; i < 60; i++) {
            if (i === 30)
                Array.prototype.indexOf = function () { return -99; };
            out.push(a.indexOf(2));
        }
    } finally {
        Array.prototype.indexOf = orig;
    }
    var s = 0;
    for (var i = 0; i < out.length; i++)
        s += out[i];
    return [s, out[29], out[30], [5, 6].indexOf(6)];
}
