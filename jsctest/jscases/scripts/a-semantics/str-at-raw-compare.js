function test() {
    var r = [];
    r.push("abc".at(0), "abc".at(-1), "abc".at(3), "abc".at(-4), "abc".at(1.7), "abc".at(NaN), "".at(0), "abc".at("1"), "abc".at(Infinity));
    r.push(String.raw`a\nb${1 + 1}A`, String.raw({ raw: ["x", "y", "z"] }, 1, 2, 3), String.raw({ raw: "abc" }, "-", "+"), String.raw({ raw: [] }), String.raw({ raw: ["a"] }, 1), String.raw`\\`, String.raw`${"q"}${"w"}`.length);
    r.push("a" < "b", "a" < "B", "B" < "a", "abc" < "abd", "abc" < "ab", "" < "a", "a" < "", "10" < "9", "10" < 9, "10" < "9a", "a" > "A", "\u00e9" > "z", "\u20ac" > "\u00ff", "\ud83d" < "\uffff", "\ud83d\ude00" < "\uffff");
    r.push("abc" === "ab" + "c", "abc" == new String("abc"), "abc" === new String("abc"), "b" >= "b", "b" <= "a", "A" <= "a", [1, 2] < [1, 3], "2" > "12", 2 > "12", "null" < null, "x" < undefined);
    var words = ["banana", "Apple", "cherry", "apple", "\u00e9clair", "Zed", "10", "9", "", "a b", "a"];
    r.push(words.slice().sort(), words.slice().sort().reverse().join());
    var cmp = 0;
    for (var i = 0; i < words.length; i++)
        for (var j = 0; j < words.length; j++)
            cmp += words[i] < words[j] ? 1 : (words[i] > words[j] ? 100 : 0);
    r.push(cmp);
    return r;
}
var hot = 100;
