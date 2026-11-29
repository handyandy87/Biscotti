var hot = 20;

function step(i, x) {
    return (x * 31 + i) % 10007;
}

function test() {
    var x = 1;
    var early = [], late = [];
    for (var i = 0; i < 20000; i++) {
        x = step(i % 50, x);
        if (i < 30)
            early.push(step(i % 50, i));
        if (i >= 19970)
            late.push(step((i - 19970) % 50, i - 19970));
    }
    var same = true;
    for (var j = 0; j < 30; j++)
        if (early[j] !== late[j])
            same = false;
    return [x, same, early.slice(0, 5).join()];
}
