var hot = 300;

function test() {
    var s = "";
    var out = [];
    for (var i = 0; i < 80; i++) {
        s += "ab" + (i % 10);
        if (i % 20 === 19)
            out.push(s.charAt(s.length - 2) + s[3] + s.charCodeAt(i));
    }
    var t = "";
    for (var i = 0; i < 40; i++)
        t = i + t + "-";
    return [out.join("|"), s.length, t.length, t.slice(0, 8), t.indexOf("39"), s.lastIndexOf("ab9")];
}
