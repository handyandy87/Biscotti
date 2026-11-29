var hot = 100;

function sum(n) {
    if (n === 0)
        return 0;
    return n + sum(n - 1);
}

function sumAcc(n, acc) {
    return n === 0 ? acc : sumAcc(n - 1, acc + n);
}

function test() {
    var a = sum(1000);
    var b = sumAcc(1000, 0);
    var c = 0;
    for (var i = 0; i < 20; i++)
        c += sum(i * 50);
    return [a, b, c, a === 1000 * 1001 / 2];
}
