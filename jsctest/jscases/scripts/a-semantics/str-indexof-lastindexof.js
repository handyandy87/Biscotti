function test() {
    var r = [];
    var s = "abcabcabc\u20acabc";
    var needles = ["abc", "c", "", "x", "\u20ac", "cabc", "abcabcabc\u20acabcz", "bca"];
    var idx = [undefined, 0, 1, 3, 8, 9, 100, -5, NaN, Infinity, -Infinity, 2.9];
    var a = [], b = [];
    for (var i = 0; i < needles.length; i++) {
        for (var j = 0; j < idx.length; j++) {
            a.push(s.indexOf(needles[i], idx[j]));
            b.push(s.lastIndexOf(needles[i], idx[j]));
        }
    }
    r.push(a.join(), b.join());
    r.push("".indexOf(""), "".lastIndexOf(""), "abc".indexOf("", 10), "abc".lastIndexOf("", -10), "abc".indexOf("c", -1), "aXbxc".indexOf("x"), "abc".includes("bc"), "abc".includes("bc", 2), "abc".startsWith("bc", 1), "abc".endsWith("ab", 2), "abc".startsWith(""), "abc".endsWith(""));
    r.push("abc".indexOf(undefined), "undefined".indexOf(), "null".indexOf(null), "a1".indexOf(1), "ab".lastIndexOf("b", 0), "ab".lastIndexOf("a", 0));
    try { "abc".includes(/a/); } catch (e) { r.push(e.constructor.name); }
    var long = "x".repeat(300) + "needle" + "y".repeat(100) + "needle";
    r.push(long.indexOf("needle"), long.lastIndexOf("needle"), long.indexOf("needle", 307), long.indexOf("needlf"), long.search(/needle/));
    var wide = long + "\u1234";
    r.push(wide.indexOf("\u1234"), wide.indexOf("needle", 400), wide.lastIndexOf("y\u1234"));
    return r;
}
var hot = 100;
