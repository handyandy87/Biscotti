var hot = 3;

function boom(n) {
    var a = [n];
    return boom(n + 1) + a.length;
}

function fib(n) {
    return n < 2 ? n : fib(n - 1) + fib(n - 2);
}

function test() {
    var r = [];
    for (var round = 0; round < 2; round++) {
        var ok = false;
        try {
            boom(0);
        } catch (e) {
            ok = e instanceof RangeError;
        }
        r.push(ok, fib(12), "ab".repeat(5), [3, 1, 2].sort().join(""));
    }
    return r;
}
