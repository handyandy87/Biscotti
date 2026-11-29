var hot = 30;

function sum(n) {
    if (n === 0)
        return 0;
    return n + sum(n - 1);
}

function depth(n) {
    return n === 0 ? 0 : 1 + depth(n - 1);
}

function test() {
    return [sum(10000), depth(9000), sum(100)];
}
