var hot = 300;

function test() {
    var s = 0;
    var out = [];
    for (var i = 0; i < 80; i++) {
        var d = i % 2 ? i + 0.5 : i;
        s += Math.floor(d) + Math.ceil(d) + Math.round(d) + Math.trunc(d) + Math.abs(-d) + Math.sign(d - 20) + Math.sqrt(i * i) + Math.fround(d) + Math.clz32(i) + Math.imul(i, 3);
        if (i === 0 || i === 1 || i === 41 || i === 79)
            out.push(Math.floor(-d), Math.ceil(-d), Math.round(-d), Math.trunc(-d), Math.round(d - 0.5));
    }
    return [s, out.join()];
}
