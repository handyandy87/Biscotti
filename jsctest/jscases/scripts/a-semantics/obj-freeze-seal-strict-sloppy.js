function test() {
    var r = [];
    var srcs = ["fr.a = 2;", "fr.c = 1;", "delete fr.a;", "fr.nested.b = 3;", "fr.arr.push(2);", "Object.defineProperty(fr, 'a', { value: 5 });", "fr.arr.length = 0;", "fr.arr[0] = 5;"];
    var fr = Object.freeze({ a: 1, nested: { b: 2 }, arr: [1] });
    function run(mode, src) {
        var f = new Function("fr", mode + src);
        try { f(fr); return "ok"; } catch (e) { return e.constructor.name; }
    }
    function strictTry(f) {
        "use strict";
        try { f(); return "ok"; } catch (e) { return e.constructor.name; }
    }
    var strictResults = [], sloppyResults = [];
    for (var i = 0; i < srcs.length; i++) {
        strictResults.push(run("'use strict'; ", srcs[i]));
        sloppyResults.push(run("", srcs[i]));
    }
    r.push(strictResults.join(), sloppyResults.join(), JSON.stringify(fr));
    var strictFns = [
        function () { "use strict"; fr.a = 2; },
        function () { "use strict"; fr.zz = 2; },
        function () { "use strict"; delete fr.a; },
        function () { "use strict"; undefinedVar = 1; },
        function () { "use strict"; "abc".length = 5; },
        function () { "use strict"; (5).x = 1; },
        function () { "use strict"; return this === undefined; },
        function () { return this === undefined; },
    ];
    var res = [];
    for (var i = 0; i < strictFns.length; i++) {
        try { res.push(strictFns[i]()); } catch (e) { res.push(e.constructor.name); }
    }
    r.push(res.join());
    var sl = Object.seal({ a: 1, b: 2 });
    sl.a = 10;
    sl.c = 3;
    delete sl.b;
    r.push(JSON.stringify(sl), Object.isSealed(sl), Object.isFrozen(sl), Object.isExtensible(sl), strictTry(function () { delete sl.b; }), strictTry(function () { sl.c = 1; }));
    var pe = Object.preventExtensions({ a: 1 });
    pe.b = 2;
    delete pe.a;
    r.push(JSON.stringify(pe), Object.isExtensible(pe), Object.isSealed(pe), Object.isFrozen(pe), Object.isFrozen(Object.preventExtensions({})), strictTry(function () { pe.q = 1; }));
    var fa = Object.freeze([1, 2, 3]);
    r.push(strictTry(function () { fa.push(4); }), strictTry(function () { fa[0] = 9; }), strictTry(function () { fa.length = 0; }), strictTry(function () { fa.pop(); }), strictTry(function () { fa.sort(); }), fa.slice().reverse().join(), fa.concat([4]).length);
    r.push(Object.isFrozen(1), Object.isFrozen("x"), Object.freeze(5), Object.isSealed(null), Object.isExtensible(1), Object.isFrozen({}), Object.isFrozen(Object.freeze({ get x() { return 1; } })));
    try { Object.setPrototypeOf(Object.preventExtensions({}), {}); } catch (e) { r.push(e.constructor.name); }
    return r;
}
var hot = 50;
