function test() {
    var r = [];
    r.push("a,b,c".split(","), "a,b,c".split(",", 2), "a,b,c".split(",", 0), "a,b,c".split(",", -1), "a,b,c".split(",", 2 ** 32 + 1), "a,b,c".split(",", undefined), "abc".split(""), "abc".split("", 2), "".split(""), "".split(","), "abc".split(), "abc".split(undefined, 0));
    r.push(",a,,b,".split(","), "abc".split("abc"), "abcabc".split("bc"), "a  b".split(" "), "aXbxc".split(/x/i), "a1b22c333".split(/\d+/), "a1b22c333".split(/(\d+)/), "a1b22c333".split(/(\d)(\d)?/, 5));
    r.push("abc".split(/(?:)/), "abc".split(/(?:)/u), "\ud83d\ude00a".split(""), "\ud83d\ude00a".split(/(?:)/u).length, "a b  c".split(/\s*/), "a,b;c".split(/[,;]/), "test".split(/(t)/), "".split(/x/), "".split(/(?:)/));
    r.push("one two  three".split(" ", 3), "k=v=w".split("=", 2), "abc".split("b", 1), "abc".split("c"), "abc".split("a"), "aaa".split("a"), "abab".split(/b/y));
    r.push("a\nb\r\nc\rd".split(/\r?\n|\r/), "2024-01-02T03:04".split(/[-T:]/).map(Number));
    var re = /,/g;
    re.lastIndex = 5;
    r.push("a,b".split(re), re.lastIndex);
    var parts = [];
    var s = "x".repeat(50) + ",y" + ",z".repeat(40);
    r.push(s.split(",").length, s.split(/,/).length, s.split(",", 3).map(function (x) { return x.length; }));
    return r;
}
var hot = 60;
