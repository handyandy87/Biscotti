var hot = 300;

function test() {
    var s = 0, c = 0, f = 0;
    for (var i = 0; i < 100; i++) {
        try {
            if (i % 3 === 0)
                throw i;
            if (i % 5 === 0)
                null.x;
            s += i;
        } catch (e) {
            c += typeof e === "number" ? 1 : 100;
            continue;
        } finally {
            f++;
        }
        s += 1;
    }
    return [s, c, f];
}
