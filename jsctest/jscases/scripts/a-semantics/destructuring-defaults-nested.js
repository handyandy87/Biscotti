function test() {
    var r = [];
    var [a, , b = 5, [c, d = 7] = [1], ...rest] = [1, 2, undefined, undefined, 5, 6];
    r.push(a, b, c, d, rest);
    var { x, y: { z = 9, w } = {}, ...others } = { x: 1, y: { w: 2 }, p: 3, q: 4 };
    r.push(x, z, w, others);
    var { length, 0: first, [length - 1]: last } = "hello";
    r.push(length, first, last);
    var calls = [];
    function def(n) { calls.push(n); return n; }
    var [e1 = def("e1"), e2 = def("e2")] = [undefined, 0];
    var { f1 = def("f1"), f2 = def("f2") } = { f2: null };
    r.push(e1, e2, f1, f2, calls.join());
    var s1, s2;
    [s1, s2] = [1, 2];
    [s1, s2] = [s2, s1];
    r.push(s1, s2);
    var obj = {};
    [obj.a, obj["b"], ...obj.rest] = [1, 2, 3, 4];
    ({ p: obj.p, q: [obj.q] } = { p: "P", q: ["Q"] });
    r.push(JSON.stringify(obj));
    function params({ a = 1, b: { c = 2 } = {} } = {}, [d, e = 5] = [], ...more) { return [a, c, d, e, more.length]; }
    r.push(params(), params({ a: 9, b: { c: 8 } }, [7], 1, 2), params(undefined, [undefined, null]));
    var arrow = ({ k }, [m] = [4]) => k + m;
    r.push(arrow({ k: 1 }), arrow({ k: 1 }, [10]));
    try { var { nope } = null; } catch (err) { r.push(err.constructor.name); }
    try { var [nope2] = undefined; } catch (err) { r.push(err.constructor.name); }
    try { var [nope3] = {}; } catch (err) { r.push(err.constructor.name); }
    try { var { nope4: { deep } } = {}; } catch (err) { r.push(err.constructor.name); }
    var [h1, h2, h3] = "ab";
    var [...all] = new Set([1, 2, 2, 3]);
    var { a: aa = 1, ...restObj } = { b: 2, c: 3 };
    r.push(h1, h2, h3, all, aa, restObj);
    for (var [k, v] of Object.entries({ one: 1, two: 2 }))
        r.push(k + v);
    for (var { id, tags: [t0] } of [{ id: 1, tags: ["x"] }, { id: 2, tags: ["y", "z"] }])
        r.push(id + t0);
    var { [("dyn" + 1)]: dyn = "dd", ["a" + "b"]: ab } = { dyn1: undefined, ab: "AB" };
    r.push(dyn, ab);
    var { toString: ts } = 5, { length: sl } = "four", { constructor: { name: cn } } = [];
    r.push(typeof ts, sl, cn);
    var holes = [, , 3];
    var [h0, h1b, h2b] = holes;
    r.push(h0, h1b, h2b);
    let i = 0;
    var arrDest = [10, 20, 30];
    [arrDest[i++], arrDest[i++]] = [arrDest[i], arrDest[i + 5]];
    r.push(arrDest.join(","), i);
    var { 0: zero, 1: one, length: len2 } = ["z", "o"];
    r.push(zero, one, len2);
    return r;
}
var hot = 60;
