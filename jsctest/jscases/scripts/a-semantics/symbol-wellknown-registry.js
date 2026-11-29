function test() {
    var r = [];
    var s1 = Symbol("a"), s2 = Symbol("a"), g1 = Symbol.for("g"), g2 = Symbol.for("g");
    r.push(s1 === s2, g1 === g2, Symbol.keyFor(g1), Symbol.keyFor(s1), Symbol.keyFor(Symbol.iterator), s1.description, Symbol().description, Symbol("").description, String(s1), s1.toString(), Symbol.for("x").toString(), typeof s1, typeof Object(s1), Object(s1) == s1, Object(s1) === s1, Object(s1).valueOf() === s1, Symbol.iterator.toString(), Symbol.asyncIterator.description);
    function E(f) {
        try { return f(); } catch (e) { return e.constructor.name; }
    }
    r.push(E(function () { return s1 + ""; }), E(function () { return +s1; }), E(function () { return `${s1}`; }), E(function () { return new Symbol(); }), E(function () { return Symbol.keyFor("x"); }), E(function () { return [s1].join(); }), E(function () { return s1 == s1; }), E(function () { return !s1; }), E(function () { return JSON.stringify(s1); }), E(function () { return JSON.stringify({ k: s1, [s1]: 1 }); }), E(function () { return JSON.stringify([s1]); }), E(function () { return Object.keys({ [s1]: 1 }).length; }));
    var tp = {
        [Symbol.toPrimitive](hint) { return hint === "number" ? 42 : hint === "string" ? "str" : "default"; }
    };
    r.push(+tp, `${tp}`, tp + "", tp * 2, tp == "default", String(tp), Number(tp), [tp] + "", new Date(tp).getTime() !== new Date(tp).getTime(), tp < 50, "k" in { str: 1 } ? 1 : 0, ({ str: "hit", default: "dflt", 42: "num" })[tp]);
    var tpBad = { [Symbol.toPrimitive]() { return {}; } };
    r.push(E(function () { return +tpBad; }));
    var dateTp = Date.prototype[Symbol.toPrimitive].call(new Date(5), "number");
    r.push(dateTp, Date.prototype[Symbol.toPrimitive].call(new Date(5), "default") === new Date(5).toString(), E(function () { return Date.prototype[Symbol.toPrimitive].call(new Date(0), "bad"); }));
    class Tagged { get [Symbol.toStringTag]() { return "TT"; } }
    r.push(String(new Tagged()), Object.prototype.toString.call(new Tagged()), Object.prototype.toString.call({ [Symbol.toStringTag]: "X" }), Object.prototype.toString.call(Object.assign(function () {}, { [Symbol.toStringTag]: "F" })), Object.prototype.toString.call(Object.assign([], { [Symbol.toStringTag]: "A" })), Map.prototype[Symbol.toStringTag], Symbol.prototype[Symbol.toStringTag], Promise.prototype[Symbol.toStringTag], JSON[Symbol.toStringTag], Math[Symbol.toStringTag], Object.prototype.toString.call(new (class extends Map {})()));
    class SpecArr extends Array { static get [Symbol.species]() { return Set; } }
    class SpecArr2 extends Array { static get [Symbol.species]() { return Array; } }
    r.push(E(function () { return new SpecArr(1, 2).map(function (x) { return x; }); }), new SpecArr2(1, 2).map(function (x) { return x; }) instanceof SpecArr2, new SpecArr2(1, 2).filter(Boolean).constructor === Array, Array[Symbol.species] === Array, Map[Symbol.species] === Map, RegExp[Symbol.species] === RegExp);
    var it = { [Symbol.iterator]() { var i = 0; return { next() { return { done: i > 2, value: i++ }; } }; } };
    r.push([...it].join(), Array.from(it).join(), new Set(it).size, Math.max(...it), (function (a, b, c) { return [a, b, c].join(); })(...it), Object.getOwnPropertyNames(Symbol).filter(function (n) { return typeof Symbol[n] === "symbol"; }).sort().join());
    var unsc = Array.prototype[Symbol.unscopables];
    r.push(unsc.flat, unsc.includes, Object.getPrototypeOf(unsc), Object.keys(unsc).length > 5);
    var re = { [Symbol.match](s) { return ["m:" + s]; }, [Symbol.replace](s, r2) { return "r:" + s + r2; }, [Symbol.search](s) { return 77; }, [Symbol.split](s, lim) { return ["sp", s, lim]; } };
    r.push("abc".match(re), "abc".replace(re, "X"), "abc".search(re), "abc".split(re, 3), "x".matchAll === undefined);
    var notRe = /a/;
    notRe[Symbol.match] = false;
    r.push("/a/".startsWith(notRe), "/a/".includes(notRe));
    return r;
}
var hot = 40;
