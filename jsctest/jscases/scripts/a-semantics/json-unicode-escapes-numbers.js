function test() {
    var r = [];
    var strs = ["plain", "quote\"s", "back\\slash", "new\nline", "tab\t", "cr\r", "\b\f\v", "\u0000\u001f\u007f", "\u2028\u2029", "caf\u00e9", "\u20ac", "\ud83d\ude00", "\ud83d", "\ude00", "\ud83d\ud83d\ude00", "a\ude00\ud83d", "\ud800", "\udfff", "\udbff\udfff", "/slash/", "</script>", "\u0080\u00ff\u0100", "\ufeff", "\u007f"];
    var out = strs.map(function (s) { return JSON.stringify(s); });
    r.push(out.join(" "));
    r.push(JSON.stringify(strs).length, JSON.stringify({ "k\n\ud83d": "\ude00" }), JSON.stringify("\u00e9").length, JSON.stringify("\ud83d\ude00").length);
    r.push(JSON.parse('"\\u0041\\u00e9\\u20ac\\ud83d\\ude00"').length, JSON.parse('"\\ud83d"').charCodeAt(0), JSON.parse('"\\ud83d\\ude00"') === "\ud83d\ude00", JSON.parse('"\\/\\b\\f\\n\\r\\t\\"\\\\"').length, JSON.parse('"\\u0000"').length, JSON.parse('"\u2028"').length, JSON.parse('"\u007f"').charCodeAt(0));
    function E(f) {
        try { return f(); } catch (e) { return e.constructor.name; }
    }
    var bad = ["{", "[1,]", "{\"a\":1,}", "'a'", "{a:1}", "01", "1.", ".5", "+1", "0x10", "NaN", "Infinity", "undefined", "\"\\x41\"", "\"\n\"", "\"\t\"", "[1 2]", "", " ", "{\"a\"}", "tru", "nul", "[", "\"abc", "\"\\u12\"", "--1", "1e", "1e+", "[]]", "1 2", "{\"a\":1}x", "/* c */1", "[1,,2]", "\"\\q\"", "-", "- 1", "\u00a01", "\ufeff1"];
    r.push(bad.map(function (s) { return E(function () { JSON.parse(s); return "ok"; }); }).join(","));
    var good = ["0", "-0", "1e3", "1E-2", "1.5e+2", "-12.5", "123456789012345678901234567890", "1e400", "-1e400", "1e-400", "5e-324", "2.4703282292062327e-324", "0.1", "0.30000000000000004", "9007199254740993", "4.9e-324", "1.7976931348623157e308", "1.7976931348623159e308", "100000000000000000000000", "0e0", "0.0", "-0.0", "1E2", "  7  ", "\t\n\r 8"];
    r.push(good.map(function (s) { var v = JSON.parse(s); return Object.is(v, -0) ? "-0" : String(v); }).join(" "));
    r.push(JSON.parse("[1,2,3]").length, JSON.parse('{"a":{"b":[true,false,null]}}').a.b.join(), JSON.parse('{"__proto__":1}').__proto__, Object.keys(JSON.parse('{"__proto__":{"x":1}}')).join(), JSON.parse('{"a":1,"a":2}').a, Object.keys(JSON.parse('{"b":1,"a":2,"1":3,"0":4}')).join(), JSON.parse(" [ 1 , 2 ] ")[1], JSON.parse("null"), JSON.parse("true"), JSON.parse('"x"'), JSON.parse(5), JSON.parse(null), JSON.parse(true), JSON.parse(new String("[1]"))[0], JSON.parse({ toString: function () { return "7"; } }));
    var u = JSON.parse('{"__proto__": {"polluted": true}}');
    r.push(u.polluted, ({}).polluted, Object.getPrototypeOf(u) === Object.prototype, u.hasOwnProperty("__proto__"));
    var seq = [];
    var res = JSON.parse('{"a":[1,{"b":2}],"c":3,"1":4,"0":5}', function (k, v) { seq.push(k); return v; });
    r.push(seq.join(), JSON.stringify(res));
    r.push(JSON.stringify(JSON.parse('{"a":1,"b":2,"c":3}', function (k, v) { return k === "b" ? undefined : v; })), JSON.stringify(JSON.parse("[1,2,3]", function (k, v) { return typeof v === "number" ? v * 2 : v; })), JSON.parse("[1,2]", function (k, v) { return k === "" ? "root" : v; }), JSON.parse("5", function (k, v) { return v + 1; }), JSON.parse('{"a":{"b":1}}', function (k, v) { if (k === "a") return this.a === v ? "same" : "diff"; return v; }).a, JSON.stringify(JSON.parse('[1,[2,[3]]]', function (k, v) { return Array.isArray(v) ? v.length : v; })));
    var big = [];
    for (var i = 0; i < 100; i++)
        big.push({ id: i, name: "n" + i, tags: ["a", "b"], v: i / 7, s: "q\"" + i });
    var text = JSON.stringify(big);
    var back = JSON.parse(text);
    r.push(text.length, back.length, back[99].v, back[50].s, JSON.stringify(back) === text, JSON.stringify(JSON.parse(text, function (k, v) { return v; })) === text);
    r.push(JSON.stringify({ a: 0.1 + 0.2, b: 1e21, c: 1e-7, d: 123456789.123456789, e: 2 ** 53, f: -1e-300, g: 5e-324, h: 1.7976931348623157e308 }));
    return r;
}
var hot = 30;
