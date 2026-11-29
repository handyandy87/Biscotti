function test() {
    var r = [];
    var o = { a: 1, b: 2, c: 3, d: 4 };
    var seen = [];
    for (var k in o) {
        seen.push(k);
        if (k === "a")
            delete o.c;
        if (k === "b")
            o.e = 5;
    }
    r.push(seen.join(), Object.keys(o).join());
    var arr = [1, 2, 3];
    arr.x = "x";
    var ks = [];
    for (var i in arr)
        ks.push(i + typeof i);
    r.push(ks.join());
    var proto = { p1: 1, shared: "proto" };
    var child = Object.create(proto);
    child.own = 1;
    child.shared = "own";
    var inh = [];
    for (var k in child)
        inh.push(k);
    r.push(inh.join());
    Object.defineProperty(child, "hidden", { value: 1, enumerable: false });
    Object.defineProperty(proto, "protoHidden", { value: 1, enumerable: false });
    var inh2 = [];
    for (var k in child)
        inh2.push(k);
    r.push(inh2.join());
    var str = [];
    for (var k in "abc")
        str.push(k);
    r.push(str.join(), (function () { var n = 0; for (var k in null) n++; for (var k in undefined) n++; for (var k in 5) n++; return n; })());
    var cnt = 0;
    var w = 0;
    while (w < 10) {
        w++;
        if (w % 2)
            continue;
        cnt += w;
        if (w > 7)
            break;
    }
    r.push(cnt, w);
    var d = 0, n = 0;
    do {
        n++;
        d += n;
    } while (d < 50);
    r.push(d, n);
    var i2 = 0;
    for (; ;) {
        if (++i2 > 5)
            break;
    }
    r.push(i2);
    var multi = [];
    for (var i = 0, j = 10; i < j; i += 3, j -= 2)
        multi.push(i + ":" + j);
    r.push(multi.join());
    var lastK;
    for (var k in { x: 1, y: 2 })
        lastK = k;
    r.push(lastK);
    var counter = 0;
    for (var i = 0; i < 1000; i++) {
        if (i % 7 === 0)
            continue;
        if (i > 500)
            break;
        counter += i & 3;
    }
    r.push(counter);
    var nestedSum = 0;
    for (var i = 0; i < 20; i++)
        for (var j = 0; j < 20; j++)
            for (var k = 0; k < 5; k++)
                nestedSum += (i ^ j) + k;
    r.push(nestedSum);
    var fi = [];
    for (var idx in [5, 6, 7])
        fi.push(idx * 2);
    r.push(fi.join(), typeof fi[0]);
    var keysLoop = {};
    for (var i = 0; i < 20; i++)
        keysLoop["k" + (i * 7 % 20)] = i;
    var acc = "";
    for (var k in keysLoop)
        acc += keysLoop[k] + ",";
    r.push(acc);
    var forOfDel = [1, 2, 3, 4];
    var fo = [];
    for (var v of forOfDel) {
        fo.push(v);
        if (v === 2)
            forOfDel.splice(0, 1);
    }
    r.push(fo.join());
    var m = 0;
    for (var i = 10; i--;)
        m += i;
    r.push(m);
    var comma = 0;
    for (var i = 0, s = ""; i < 4; s += i, i++)
        comma += i;
    r.push(comma);
    var dflt = [];
    for (var i = 0; i < 3; i++)
        for (var j = 0; j < 3; j++) {
            if (j === 1) break;
            dflt.push(i + "" + j);
        }
    r.push(dflt.join());
    return r;
}
var hot = 60;
