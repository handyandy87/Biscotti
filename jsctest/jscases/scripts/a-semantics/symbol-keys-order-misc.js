function test() {
    var r = [];
    var a = Symbol("a"), b = Symbol("b"), c = Symbol.for("c");
    var o = { x: 1, [b]: 2, 1: 3, [a]: 4, y: 5, [c]: 6, 0: 7 };
    r.push(Reflect.ownKeys(o).map(String).join(), Object.keys(o).join(), Object.getOwnPropertySymbols(o).map(String).join(), JSON.stringify(o), Object.entries(o).join(";"));
    var copy = Object.assign({}, o);
    var spread = { ...o };
    r.push(Reflect.ownKeys(copy).map(String).join(), Reflect.ownKeys(spread).map(String).join(), copy[a], spread[c]);
    var seen = [];
    for (var k in o)
        seen.push(k);
    r.push(seen.join());
    Object.defineProperty(o, a, { enumerable: false });
    r.push(Object.getOwnPropertySymbols(o).length, Object.assign({}, o)[a], { ...o }[a], o.propertyIsEnumerable(a), o.propertyIsEnumerable(b));
    delete o[b];
    o[b] = "again";
    r.push(Reflect.ownKeys(o).map(String).join());
    var cls = class { static [a] = 1; static [b]() { return "m"; } [c] = "field"; };
    r.push(cls[a], cls[b](), new cls()[c], Reflect.ownKeys(cls).map(String).join());
    var m = new Map([[a, 1], [b, 2]]);
    var ws = new WeakMap();
    var wo = {};
    ws.set(wo, a);
    r.push(m.get(a), m.has(Symbol("a")), ws.get(wo) === a, [...m.keys()].map(String).join());
    var sy = {};
    sy[a] = 1;
    sy[a]++;
    sy[a] += 10;
    r.push(sy[a], a in sy, delete sy[a], a in sy, Object.getOwnPropertySymbols(sy).length);
    var descs = Object.getOwnPropertyDescriptors({ [a]: 1, z: 2 });
    r.push(Reflect.ownKeys(descs).map(String).join(), descs[a].value);
    r.push(Symbol.for("c") === c, Symbol.keyFor(c), Object(c) instanceof Symbol, Symbol.prototype.toString.call(c), Symbol.prototype.valueOf.call(Object(c)) === c, a.description, (function () { return typeof Symbol.iterator; })(), Object.getOwnPropertyNames(Symbol.prototype).sort().join(), Symbol.length, Symbol.name);
    var big = {};
    var syms = [];
    for (var i = 0; i < 30; i++) {
        var s = Symbol("s" + i);
        syms.push(s);
        big[s] = i;
        big["k" + i] = i;
    }
    r.push(Object.getOwnPropertySymbols(big).every(function (s, i) { return s === syms[i]; }), Object.keys(big).length, syms.reduce(function (acc, s) { return acc + big[s]; }, 0));
    return r;
}
var hot = 50;
