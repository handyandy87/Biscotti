var hot = 200;

function test() {
    var s = 0, c = 0;
    outer:
    for (var i = 0; i < 30; i++) {
        inner:
        for (var j = 0; j < 30; j++) {
            if (j === 20)
                continue outer;
            if ((i + j) % 7 === 0)
                continue inner;
            if (i === 25)
                break outer;
            s += i * j;
            c++;
        }
    }
    var w = 0;
    blk: {
        for (var k = 0; k < 100; k++) {
            w += k;
            if (w > 500)
                break blk;
        }
        w = -1;
    }
    return [s, c, w];
}
