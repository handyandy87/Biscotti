function test() {
    var r = [];
    var a = "hello";
    var b = "h\u00e9llo";
    var c = "h\u20acllo";
    var d = a + c;
    var e = c.slice(2) + a;
    r.push(d, e, d.length, e.length, d === "hello" + "h\u20acllo", a + b === "helloh\u00e9llo", (a + c).indexOf("\u20ac"), (c + a).lastIndexOf("l"));
    r.push(c.slice(0, 1) + c.slice(2), c.replace("\u20ac", "e") === "hello", c.replace("\u20ac", "e") == a, ("x" + c).substring(1, 2), c.charCodeAt(1), c.split("\u20ac"));
    var m = "";
    for (var i = 0; i < 30; i++)
        m += i % 7 === 0 ? "\u0100" : "a";
    r.push(m, m.length, m.indexOf("\u0100", 1), m.lastIndexOf("\u0100"), m.split("\u0100").length);
    var n = m.replace(/\u0100/g, "b");
    r.push(n, n === "baaaaaabaaaaaabaaaaaabaaaaaabaaa".slice(0, 30) || n.length, n.charCodeAt(7));
    var keys = {};
    keys[a] = 1;
    keys[c.replace("\u20ac", "e")] = 2;
    keys["h\u00e9llo"] = 3;
    keys[b] = 4;
    r.push(Object.keys(keys), keys.hello, keys[b]);
    var parts = [a, b, c, "", "\u00ff", "\u0100"];
    var joined = parts.join("\u00e9");
    r.push(joined, joined.length, joined.split("\u00e9").length, parts.map(function (p) { return p.length; }).join());
    r.push("\u00ff" < "\u0100", "\u00ff".charCodeAt(0) + "\u0100".charCodeAt(0), ("\u00ff" + "\u0100").length, "\u0100".slice(0, 0) === "", ("a" + "\u0100").slice(0, 1) === "a");
    return r;
}
var hot = 100;
