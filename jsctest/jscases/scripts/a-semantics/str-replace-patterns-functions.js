function test() {
    var r = [];
    r.push("abc".replace("b", "[$&]"), "abc".replace("b", "[$`]"), "abc".replace("b", "[$']"), "abc".replace("b", "$$"), "abc".replace("b", "$1"), "abc".replace("b", "$"), "abc".replace("b", "$0"), "abc".replace("b", "$<x>"));
    r.push("abcabc".replace("b", "X"), "abcabc".replaceAll("b", "X"), "abcabc".replaceAll("b", "[$&]"), "aaa".replaceAll("a", "$`"), "aaa".replaceAll("", "-"), "abc".replace("", "-"), "abc".replaceAll("abc", ""), "x".replaceAll("x", "$'$`"));
    r.push("John Smith".replace(/(\w+)\s(\w+)/, "$2, $1"), "abc".replace(/(?<first>a)/, "<$<first>>"), "abc".replace(/(a)(b)?(x)?/, "[$1|$2|$3|$4]"), "abcdefghijkl".replace(/(a)(b)(c)(d)(e)(f)(g)(h)(i)(j)(k)/, "$11-$10-$1-$01-$12"));
    r.push("a1b2c3".replace(/\d/g, function (m, off, str) { return "<" + m + off + str.length + ">"; }), "abc".replace(/(?<l>b)/, function () { var a = arguments; return a.length + ":" + typeof a[a.length - 1] + ":" + a[a.length - 1].l; }), "abc".replace("b", function (m, o, s) { return [m, o, s].join("/"); }));
    r.push("aaa".replace(/a/g, function () { return arguments[1]; }), "abc".replace(/x/g, "y"), "abc".replace(/b/, undefined), "abc".replace("b", null), "abc".replace("b", 12), "a.b".replace(".", "!"), "a.b".replace(/./g, "!"));
    var calls = [];
    "abcabc".replaceAll("b", function (m, o) { calls.push(o); return ""; });
    r.push(calls);
    try { "a".replaceAll(/a/, "b"); } catch (e) { r.push(e.constructor.name); }
    r.push("aAaA".replace(/a/gi, function (m) { return m === "a" ? "1" : "2"; }), "x-y_z".replace(/[-_](.)/g, function (_, c) { return c.toUpperCase(); }));
    var re = /a/g;
    re.lastIndex = 2;
    r.push("aaaa".replace(re, "b"), re.lastIndex, "\ud83d\ude00".replace(/(?:)/gu, "-"), "\ud83d\ude00".replace(/(?:)/g, "-").length);
    return r;
}
var hot = 60;
