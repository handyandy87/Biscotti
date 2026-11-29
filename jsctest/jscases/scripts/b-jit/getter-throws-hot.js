var hot = 300;

function test() {
    var n = 0;
    var o = {
        get v() {
            n++;
            if (n % 7 === 0)
                throw new Error("g" + n);
            return n;
        }
    };
    var errs = [], s = 0;
    for (var i = 0; i < 70; i++) {
        try {
            s += o.v;
        } catch (e) {
            errs.push(e.message);
        }
    }
    return [s, errs.length, errs.slice(0, 3).join(), n];
}
