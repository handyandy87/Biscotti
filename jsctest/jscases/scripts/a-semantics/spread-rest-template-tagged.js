function test() {
    var r = [];
    function f(a, b, c, ...d) { return [a, b, c, d.length, arguments.length]; }
    r.push(f(...[1, 2]), f(0, ...[1, 2, 3, 4, 5], 9), f(...[], ...[1], ...[2, 3]), f(...new Set([7, 8, 9]), ..."xy"));
    var a = [1, 2], b = [...a, ...a, 3, ...[[4]], ..."hi"];
    r.push(b, [...[, 1]].length, 0 in [...[, 1]], Math.max(...[1, 5, 3], 4), [...a].concat(a) !== a, new Array(...[3]).length, new Date(...[2020, 0, 1]).getFullYear());
    var big = [];
    for (var i = 0; i < 150; i++)
        big.push(i);
    r.push(Math.max(...big), f(...big).slice(3), [...big, ...big].length);
    var name = "w", n = 3, o = { v: [1, 2] };
    r.push(`hello ${name}`, `${n}${n}`, `a${n + 1}b${o.v}c${o.v[1]}`, `nested ${`inner ${`deep ${n}`}`}`, `${1}${2}${3}`, `${"x".repeat(3)}`, `multi
line`.length, `\${escaped}`, `${{ toString() { return "ts"; } }}`, `${[1, [2, 3]]}`, `${null} ${undefined} ${true}`, `${-0}`, `${1e21}`, `${Symbol.iterator.description}`);
    try { `${Symbol()}`; } catch (e) { r.push(e.constructor.name); }
    function tag(strings, ...vals) { return JSON.stringify([strings, strings.raw, vals, Array.isArray(strings), Object.isFrozen(strings)]); }
    r.push(tag`a${1}b${2}c`, tag`\n${"x"}\t`, tag``, tag`${1}`, tag`${1}${2}`, tag`line1
line2`);
    var cache = [];
    function same(s) { cache.push(s); return s; }
    for (var i = 0; i < 3; i++)
        same`site`;
    function other() { return same`site`; }
    other();
    r.push(cache[0] === cache[1], cache[1] === cache[2], cache[2] === cache[3]);
    r.push(String.raw`\n${1}\u00e9\x41`, String.raw`a${"b"}c`.length, ((s) => s.raw[0])`\u{1F600}`, ((s) => s[0])`\xZZ`, ((s) => s.raw[0])`\xZZ`);
    var tagObj = { m(s, v) { return this.p + s[0] + v; }, p: "P" };
    r.push(tagObj.m`x${5}`, (function () { return function (s) { return s.length; }; })()`a${1}b${2}c`);
    var restOnly = (...args) => args.length;
    r.push(restOnly(), restOnly(undefined), restOnly(...[1, 2, 3]), ((a, ...[b, c]) => [a, b, c])(1, 2, 3), ((...[x, y]) => y)(1, 2));
    r.push(((a, b = a, ...c) => [a, b, c])(1), (function (a, b) { return arguments.length; })(...[1, 2, 3]));
    var objSpread = { ...{ a: 1 }, ...[5, 6], ..."ab", b: 2 };
    r.push(objSpread);
    return r;
}
var hot = 50;
