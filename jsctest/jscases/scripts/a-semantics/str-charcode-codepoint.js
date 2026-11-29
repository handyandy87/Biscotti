function test() {
    var r = [];
    var s = "a\ud83d\ude00b\ud83dc\ude00\u00e9\u20ac";
    var cc = [], cp = [];
    for (var i = 0; i <= s.length; i++) {
        cc.push(s.charCodeAt(i));
        cp.push(s.codePointAt(i));
    }
    r.push(cc.join(), cp.join());
    r.push(s.charCodeAt(-1), s.codePointAt(-1), s.charCodeAt(1.9), s.charCodeAt("2"), s.charCodeAt(), "x".charCodeAt(NaN), s.charAt(100), s.charAt(-1), s[100], s.at(-1), s.at(-100));
    r.push(String.fromCharCode(65, 66.9, 0x10041, -1, 0x1ffff, NaN, "67"), String.fromCharCode().length, String.fromCharCode(0xd83d, 0xde00) === "\ud83d\ude00");
    r.push(String.fromCodePoint(0x1f600, 65, 0x10ffff).length, String.fromCodePoint(0x1f600) === "\ud83d\ude00", String.fromCodePoint(0xd800).length);
    try { String.fromCodePoint(0x110000); } catch (e) { r.push(e.constructor.name); }
    try { String.fromCodePoint(-1); } catch (e) { r.push(e.constructor.name); }
    try { String.fromCodePoint(1.5); } catch (e) { r.push(e.constructor.name); }
    r.push([..."a\ud83d\ude00b"].length, [..."\ud83d"].length, Array.from("\ud83d\ude00\ud83d\ude00x").map(function (c) { return c.codePointAt(0); }).join());
    var sum = 0;
    for (var i = 0; i < 0x30000; i += 997)
        sum += String.fromCodePoint(i).length + String.fromCodePoint(i).codePointAt(0);
    r.push(sum);
    r.push("\u{1F600}".length, "\u{10FFFF}".charCodeAt(0), "\u{10FFFF}".charCodeAt(1), "\u0000".length, "a\0b".charCodeAt(1));
    return r;
}
var hot = 100;
