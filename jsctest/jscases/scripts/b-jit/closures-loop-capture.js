var hot = 200;

function test() {
    var fs = [];
    for (var i = 0; i < 50; i++)
        fs.push(function () { return i; });
    var gs = [];
    for (let j = 0; j < 50; j++)
        gs.push(function () { return j++; });
    var hs = [];
    for (let k = 0; k < 50; k++) {
        let m = k * 2;
        hs.push(() => k + m);
    }
    var s = 0;
    for (var q = 0; q < 50; q++)
        s += fs[q]() + gs[q]() + gs[q]() + hs[q]();
    return [s, fs[0](), gs[3](), hs[49]()];
}
