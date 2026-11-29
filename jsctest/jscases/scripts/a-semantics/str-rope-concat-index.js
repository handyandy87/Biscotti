function test() {
    var r = [];
    var s = "";
    for (var i = 0; i < 300; i++)
        s += String.fromCharCode(97 + i % 26);
    r.push(s.length, s[0], s[299], s.charCodeAt(150), s.indexOf("xyz"), s.slice(100, 110));
    var t = "start";
    for (var i = 0; i < 50; i++)
        t = t + i + (i & 1 ? "-" : "+");
    r.push(t, t.length, t.charAt(10), t.lastIndexOf("4"));
    var u = "";
    for (var i = 0; i < 40; i++)
        u = i % 2 ? u + "ab" : "cd" + u;
    r.push(u, u.length, u.split("a").length, u[13], u.indexOf("abab"));
    var left = "L", right = "R";
    for (var i = 0; i < 12; i++) {
        var next = left + right;
        right = right + left;
        left = next;
    }
    r.push(left.length, right.length, left.slice(0, 20), right.slice(-20), left === right, left[4095], right[4095]);
    var parts = [];
    for (var i = 0; i < 100; i++)
        parts.push("p" + i);
    var joined = parts.join(",");
    var rope = "";
    for (var i = 0; i < 100; i++)
        rope += (i ? "," : "") + "p" + i;
    r.push(joined === rope, rope.length, rope.charCodeAt(rope.length - 1));
    var w = "x";
    for (var i = 0; i < 8; i++)
        w += w;
    r.push(w.length, w[255], w + 1 === "x".repeat(256) + "1", (w + "\u1234").length, (w + "\u1234").charCodeAt(256));
    var h = 0;
    for (var i = 0; i < s.length; i++)
        h = (h * 31 + s.charCodeAt(i)) | 0;
    r.push(h);
    return r;
}
var hot = 100;
