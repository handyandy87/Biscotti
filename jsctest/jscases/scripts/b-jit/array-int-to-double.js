var hot = 300;

function test() {
    var a = [];
    for (var i = 0; i < 60; i++)
        a[i] = i;
    var before = 0;
    for (var i = 0; i < 60; i++)
        before += a[i];
    var b = [1, 2, 3, 4];
    var out = [];
    for (var i = 0; i < 60; i++) {
        b[i % 4] = i === 40 ? 0.5 : b[i % 4] + 1;
        out.push(b[i % 4]);
    }
    return [before, out[39], out[40], out.slice(-4).join(), b.join()];
}
