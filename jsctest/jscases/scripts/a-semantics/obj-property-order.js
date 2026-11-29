function test() {
    var r = [];
    var o = { b: 1, 2: "two", a: 2, 1: "one", [Symbol("s")]: 3, "10": "ten", "-1": "neg", "01": "lead", 4294967294: "maxidx", 4294967295: "notidx", 1.5: "frac", z: 4 };
    r.push(Object.keys(o).join(), JSON.stringify(o), Object.getOwnPropertyNames(o).join(), Reflect.ownKeys(o).length, Object.getOwnPropertySymbols(o).length);
    var seen = [];
    for (var k in o)
        seen.push(k);
    r.push(seen.join());
    var p = {};
    p.x = 1;
    p[3] = 1;
    p.y = 1;
    p[1] = 1;
    delete p.x;
    p.x = 2;
    r.push(Object.keys(p).join(), Object.entries(p).join(";"), Object.values(p).join());
    var base = { inherited: 1, 5: "five" };
    var child = Object.create(base);
    child.own = 1;
    child[2] = 1;
    var ks = [];
    for (var k in child)
        ks.push(k);
    r.push(ks.join(), Object.keys(child).join());
    var shadow = Object.create({ a: 1, b: 2 });
    shadow.b = 3;
    shadow.c = 4;
    var sk = [];
    for (var k in shadow)
        sk.push(k);
    r.push(sk.join());
    var arr = ["a", "b"];
    arr.extra = 1;
    arr[5] = "f";
    r.push(Object.keys(arr).join(), Reflect.ownKeys(arr).join());
    var s1 = Symbol("one"), s2 = Symbol.for("two");
    var sy = { [s1]: 1, x: 2, [s2]: 3, 0: 4 };
    r.push(Reflect.ownKeys(sy).map(String).join(), Object.keys(sy).join(), JSON.stringify(sy), Object.assign({}, sy)[s2]);
    var big = {};
    for (var i = 0; i < 60; i++)
        big["k" + (i * 7 % 60)] = i;
    for (var i = 0; i < 20; i++)
        big[i * 13 % 20] = i;
    r.push(Object.keys(big).join());
    delete big.k0;
    delete big[3];
    big.k0 = 1;
    r.push(Object.keys(big).slice(0, 5).join(), Object.keys(big).slice(-3).join());
    return r;
}
var hot = 60;
