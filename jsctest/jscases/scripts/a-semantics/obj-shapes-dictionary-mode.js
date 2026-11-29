function test() {
    var r = [];
    function P(a, b) { this.a = a; this.b = b; }
    var ps = [];
    for (var i = 0; i < 50; i++)
        ps.push(new P(i, i * 2));
    var s = 0;
    for (var i = 0; i < 50; i++)
        s += ps[i].a + ps[i].b;
    r.push(s);
    var mixed = [];
    for (var i = 0; i < 40; i++) {
        var o = {};
        if (i % 2) { o.x = i; o.y = 1; } else { o.y = 1; o.x = i; }
        if (i % 3 === 0) o.z = i;
        if (i % 5 === 0) { delete o.y; }
        mixed.push(o);
    }
    var total = 0;
    for (var i = 0; i < 40; i++)
        total += (mixed[i].x | 0) + (mixed[i].y | 0) * 3 + (mixed[i].z | 0) * 5 + Object.keys(mixed[i]).length * 7;
    r.push(total, Object.keys(mixed[1]).join(), Object.keys(mixed[0]).join(), Object.keys(mixed[5]).join(), Object.keys(mixed[6]).join());
    var dict = {};
    for (var i = 0; i < 150; i++)
        dict["key" + i] = i;
    var sum = 0;
    for (var i = 0; i < 150; i++)
        sum += dict["key" + i];
    for (var i = 0; i < 150; i += 2)
        delete dict["key" + i];
    var left = 0;
    for (var k in dict)
        left += dict[k];
    r.push(sum, Object.keys(dict).length, left, dict.key1, dict.key0, "key149" in dict);
    dict.key0 = "back";
    r.push(Object.keys(dict).pop(), Object.keys(dict).slice(0, 3).join());
    var poly = [{ a: 1 }, { b: 2, a: 3 }, { a: 5, c: 1, d: 2 }, Object.create({ a: 7 }), (function () { var o = { q: 1 }; o.a = 9; return o; })(), [], "str", 5, function () {}, new P(11, 1)];
    var read = 0;
    for (var rep = 0; rep < 3; rep++)
        for (var i = 0; i < poly.length; i++)
            read += poly[i].a | 0;
    r.push(read);
    var counter = { n: 0 };
    function bump(o) { o.n++; return o.n; }
    for (var i = 0; i < 30; i++)
        bump(counter);
    var withGetter = { get n() { return 100; }, set n(v) {} };
    var frozen = Object.freeze({ n: 5 });
    var res = [bump(counter), bump(withGetter), bump(frozen), bump(Object.create(counter)), bump({ n: "s" }), bump({})];
    r.push(res.join(), counter.n);
    function getProp(o, k) { return o[k]; }
    var keys = ["a", "b", "length", 0, "1", "toString", "nope", Symbol.iterator];
    var objs = [{ a: 1, b: 2 }, [10, 20], "str", { 0: "z" }];
    var out = [];
    for (var oi = 0; oi < objs.length; oi++)
        for (var ki = 0; ki < keys.length; ki++) {
            var v = getProp(objs[oi], keys[ki]);
            out.push(typeof v === "function" ? "fn" : String(v));
        }
    r.push(out.join());
    var cls = [];
    for (var i = 0; i < 20; i++)
        cls.push(i % 2 ? new (class A { constructor() { this.v = 1; } })() : new (class B { constructor() { this.w = 2; } })());
    r.push(cls.map(function (c) { return c.v || c.w; }).join(""), cls[0].constructor.name, cls[1].constructor.name);
    var protoChange = { x: 1 };
    var child = Object.create(protoChange);
    var reads = [];
    for (var i = 0; i < 5; i++) {
        reads.push(child.x);
        if (i === 1)
            protoChange.x = 2;
        if (i === 2)
            child.x = 3;
        if (i === 3)
            delete child.x;
        if (i === 3)
            Object.setPrototypeOf(child, { x: 4 });
    }
    r.push(reads.join());
    var arrLike = { length: 3, 0: "a", 1: "b", 2: "c" };
    var propCount = 0;
    for (var i = 0; i < 10; i++) {
        arrLike["p" + i] = i;
        propCount += Object.keys(arrLike).length;
    }
    r.push(propCount);
    return r;
}
var hot = 30;
