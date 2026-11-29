var hot = 300;

function test() {
    var f = new Float32Array(2);
    var out = [];
    var s = 0;
    for (var i = 0; i < 80; i++) {
        f[0] = 0.1 * (i + 1);
        f[1] = 16777216 + i;
        s += f[0] + f[1];
        if (i === 0 || i === 7 || i === 79)
            out.push(f[0], f[1], Math.fround(0.1 * (i + 1)) === f[0]);
    }
    return [s, out];
}
