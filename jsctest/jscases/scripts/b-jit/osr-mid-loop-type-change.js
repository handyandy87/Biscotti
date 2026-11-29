var hot = 20;

function test() {
    var x = 0;
    var snap = [];
    for (var i = 0; i < 30000; i++) {
        x = x + 1;
        if (i === 5000)
            x = x + 0.5;
        if (i === 10000)
            x = x * 100000;
        if (i === 20000)
            x = x - 1.5e9;
        if (i === 100 || i === 5001 || i === 10001 || i === 20001 || i === 29999)
            snap.push(x);
    }
    return [x, snap];
}
