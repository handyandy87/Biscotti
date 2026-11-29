var hot = 300;

function test() {
    var x = 1;
    var out = [];
    var s = 0;
    for (var i = 0; i < 70; i++) {
        if (i === 30)
            x = x / 0;
        if (i === 40)
            x = x - x;
        if (i === 50)
            x = 5;
        x = x + 1;
        s += x === x ? 1 : 0;
        if (i === 29 || i === 30 || i === 40 || i === 50)
            out.push(x);
    }
    return [out.join(), s, Infinity - Infinity, 0 * Infinity, -Infinity < 0, NaN !== NaN];
}
