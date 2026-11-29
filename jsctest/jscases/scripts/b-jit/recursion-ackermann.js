var hot = 60;

function ack(m, n) {
    if (m === 0)
        return n + 1;
    if (n === 0)
        return ack(m - 1, 1);
    return ack(m - 1, ack(m, n - 1));
}

function test() {
    return [ack(0, 5), ack(1, 5), ack(2, 3), ack(2, 6), ack(3, 3)];
}
