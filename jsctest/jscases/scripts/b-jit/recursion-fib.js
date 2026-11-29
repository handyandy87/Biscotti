var hot = 60;

function fib(n) {
    return n < 2 ? n : fib(n - 1) + fib(n - 2);
}

function test() {
    var r = [];
    for (var i = 0; i < 16; i++)
        r.push(fib(i));
    return [r.join(), fib(17)];
}
