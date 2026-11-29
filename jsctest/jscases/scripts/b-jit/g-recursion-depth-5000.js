var hot = 20;

function down(n, acc) {
    if (n === 0)
        return acc;
    return down(n - 1, (acc * 6 + n) % 1000003);
}

function sum(n) {
    return n === 0 ? 0 : n + sum(n - 1);
}

function test() {
    return [down(5000, 1), sum(5000)];
}
