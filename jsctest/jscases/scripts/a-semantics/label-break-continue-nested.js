function test() {
    var r = [];
    var log = [];
    outer: for (var i = 0; i < 5; i++) {
        inner: for (var j = 0; j < 5; j++) {
            if (j === 1)
                continue inner;
            if (j === 3)
                continue outer;
            if (i === 3)
                break outer;
            log.push(i + "" + j);
        }
        log.push("end" + i);
    }
    r.push(log.join());
    var count = 0;
    a: while (true) {
        b: do {
            count++;
            if (count > 10)
                break a;
            if (count % 2)
                continue b;
            c: for (var k = 0; k < 3; k++) {
                if (k === 1)
                    continue a;
            }
        } while (count < 100);
    }
    r.push(count);
    var found = [];
    search: for (var x = 1; x < 20; x++) {
        for (var y = x; y < 20; y++) {
            for (var z = y; z < 20; z++) {
                if (x * x + y * y === z * z) {
                    found.push(x + "," + y + "," + z);
                    if (found.length === 4)
                        break search;
                    continue search;
                }
            }
        }
    }
    r.push(found.join(";"));
    blk: {
        log = ["start"];
        if (found.length)
            break blk;
        log.push("never");
    }
    r.push(log.join());
    var res = [];
    lbl: {
        res.push(1);
        inner2: {
            res.push(2);
            break lbl;
        }
        res.push("skipped");
    }
    r.push(res.join());
    function f() {
        outer: for (var i = 0; i < 3; i++) {
            try {
                for (var j = 0; j < 3; j++) {
                    try {
                        if (j === 1)
                            continue outer;
                        if (i === 2)
                            return "ret" + i + j;
                    } finally {
                        res.push("fin" + i + j);
                    }
                }
            } finally {
                res.push("ofin" + i);
            }
        }
        return "end";
    }
    res = [];
    r.push(f(), res.join());
    var s = 0;
    loop1: for (var a1 = 0; a1 < 10; a1++) {
        loop2: for (var a2 = 0; a2 < 10; a2++) {
            loop3: for (var a3 = 0; a3 < 10; a3++) {
                if (a3 > a2)
                    continue loop2;
                if (a2 > a1)
                    continue loop1;
                s += a1 * 100 + a2 * 10 + a3;
            }
        }
    }
    r.push(s);
    var forIn = [];
    fi: for (var k in { a: 1, b: 2, c: 3 }) {
        for (var q of [1, 2, 3]) {
            if (q === 2)
                continue fi;
            forIn.push(k + q);
        }
    }
    r.push(forIn.join());
    var w = 0;
    x1: x2: x3: for (; w < 5; w++) {
        if (w === 2)
            continue x1;
        if (w === 4)
            break x3;
    }
    r.push(w);
    var sw = [];
    sl: for (var i = 0; i < 4; i++) {
        switch (i) {
        case 1:
            continue sl;
        case 3:
            break sl;
        default:
            sw.push(i);
        }
        sw.push("after" + i);
    }
    r.push(sw.join());
    return r;
}
var hot = 60;
