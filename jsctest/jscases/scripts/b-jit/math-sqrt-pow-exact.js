var hot = 300;

function test() {
    var s = 0;
    for (var i = 0; i < 70; i++) {
        s += Math.sqrt(i * i) + Math.pow(2, i % 20) + Math.pow(i % 5, 3) + Math.abs(i - 35) + (i ** 2) + Math.pow(-2, i % 4);
        s += Math.sqrt(i + 0.25) * 0;
    }
    return [s, Math.sqrt(-1), Math.sqrt(2) * Math.sqrt(2) > 2, Math.pow(2, -1), Math.pow(0, 0), Math.pow(NaN, 0), 2 ** 10, Math.sqrt(1e300 * 1e10)];
}
