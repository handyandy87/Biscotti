var hot = 300;

function test() {
    var s = 0;
    var out = [];
    for (var i = 0; i < 100; i++) {
        var n = i - 40;
        s += (1 << n) + (-1 >> n) + (-1 >>> n) + (0x12345678 >>> (n & 31));
        if (i === 40 || i === 72 || i === 73)
            out.push(1 << n, -1 >>> n, -8 >> n);
    }
    return [s, out.join()];
}
