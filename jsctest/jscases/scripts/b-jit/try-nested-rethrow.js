var hot = 300;

function test() {
    var log = [];
    for (var i = 0; i < 40; i++) {
        try {
            try {
                if (i % 2)
                    throw new Error("a" + i);
                if (i % 3 === 0)
                    throw i;
            } catch (e) {
                if (typeof e === "number")
                    throw e + 1000;
                log.push(e.message);
            } finally {
                log.push("f");
            }
        } catch (outer) {
            log.push(outer);
        }
    }
    var counts = {};
    for (var i = 0; i < log.length; i++) {
        var k = typeof log[i] === "number" ? "n" : log[i][0];
        counts[k] = (counts[k] || 0) + 1;
    }
    return [log.length, counts, log.slice(0, 6).join()];
}
