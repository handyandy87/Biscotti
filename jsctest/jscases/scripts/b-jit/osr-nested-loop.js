var hot = 20;

function test() {
    var s = 0;
    for (var i = 0; i < 200; i++)
        for (var j = 0; j < 150; j++)
            s += (i ^ j) & 15;
    var c = 0;
    var i = 0;
    while (i < 20000) {
        i += 3;
        c++;
    }
    var k = 0;
    do {
        k += 7;
    } while (k < 20000);
    return [s, c, i, k];
}
