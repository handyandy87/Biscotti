var hot = 3;

function test() {
    var log = [];
    function rec(n) {
        try {
            return rec(n + 1);
        } finally {
            if (n === 0)
                log.push("f0");
        }
    }
    try {
        rec(0);
    } catch (e) {
        log.push(e instanceof RangeError);
    }
    var o = {};
    for (var i = 0; i < 50; i++)
        o["k" + i] = i;
    log.push(Object.keys(o).length);
    return log;
}
