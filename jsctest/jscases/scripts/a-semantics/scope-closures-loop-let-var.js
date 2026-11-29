function test() {
    var r = [];
    var fs = [];
    for (var i = 0; i < 4; i++)
        fs.push(function () { return i; });
    r.push(fs.map(function (f) { return f(); }));
    fs = [];
    for (let i = 0; i < 4; i++)
        fs.push(function () { return i; });
    r.push(fs.map(function (f) { return f(); }));
    fs = [];
    for (let i = 0; i < 4; i++) {
        fs.push(function () { return i++; });
    }
    r.push(fs.map(function (f) { return f() + f(); }));
    fs = [];
    for (let i = 0; i < 6; i += 2) {
        fs.push(function () { return i; });
        i++;
    }
    r.push(fs.map(function (f) { return f(); }));
    fs = [];
    for (var k in { a: 1, b: 2, c: 3 })
        fs.push(function () { return k; });
    r.push(fs.map(function (f) { return f(); }));
    fs = [];
    for (let k in { a: 1, b: 2, c: 3 })
        fs.push(function () { return k; });
    r.push(fs.map(function (f) { return f(); }));
    fs = [];
    for (const v of [10, 20, 30])
        fs.push(function () { return v; });
    r.push(fs.map(function (f) { return f(); }));
    fs = [];
    var j = 0;
    while (j < 3) {
        let c = j * 10;
        fs.push(function () { return c + j; });
        j++;
    }
    r.push(fs.map(function (f) { return f(); }));
    fs = [];
    for (let i = 0, g = function () { return i; }; i < 3; i++)
        fs.push(g);
    r.push(fs.map(function (f) { return f(); }));
    var counters = [];
    for (let n = 0; n < 3; n++) {
        let count = n * 100;
        counters.push({ inc: function () { return ++count; }, get: function () { return count; } });
    }
    counters[0].inc();
    counters[0].inc();
    counters[2].inc();
    r.push(counters.map(function (c) { return c.get(); }));
    var out = [];
    for (let a = 0; a < 2; a++)
        for (let b = 0; b < 2; b++)
            out.push(function () { return a * 10 + b; });
    r.push(out.map(function (f) { return f(); }));
    var x = 1;
    var getX = function () { return x; };
    x = 2;
    r.push(getX());
    x = 3;
    r.push(getX());
    var lets = [];
    for (let i = 0; i < 3; i++) {
        lets.push(() => i);
        if (i === 1)
            continue;
    }
    r.push(lets.map(function (f) { return f(); }));
    return r;
}
var hot = 100;
