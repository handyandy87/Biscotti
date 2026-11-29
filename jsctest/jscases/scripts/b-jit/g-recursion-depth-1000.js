var hot = 100;

function down(n, acc) {
    if (n === 0)
        return acc;
    return down(n - 1, (acc * 5 + n) % 1000003);
}

function sum(n) {
    return n === 0 ? 0 : n + sum(n - 1);
}

function test() {
    return [down(1000, 1), sum(1000)];
}
