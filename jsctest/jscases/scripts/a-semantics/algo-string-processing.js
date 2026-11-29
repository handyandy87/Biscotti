function test() {
    var r = [];
    var chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    function b64(bytes) {
        var out = "";
        for (var i = 0; i < bytes.length; i += 3) {
            var n = (bytes[i] << 16) | ((bytes[i + 1] || 0) << 8) | (bytes[i + 2] || 0);
            out += chars[(n >> 18) & 63] + chars[(n >> 12) & 63] + (i + 1 < bytes.length ? chars[(n >> 6) & 63] : "=") + (i + 2 < bytes.length ? chars[n & 63] : "=");
        }
        return out;
    }
    function bytesOf(s) { var b = []; for (var i = 0; i < s.length; i++) b.push(s.charCodeAt(i) & 255); return b; }
    r.push(b64(bytesOf("")), b64(bytesOf("f")), b64(bytesOf("fo")), b64(bytesOf("foo")), b64(bytesOf("foobar")), b64(bytesOf("Many hands make light work.")));
    function unb64(s) {
        var out = [], buf = 0, bits = 0;
        for (var i = 0; i < s.length; i++) {
            var v = chars.indexOf(s[i]);
            if (v < 0)
                continue;
            buf = (buf << 6) | v;
            bits += 6;
            if (bits >= 8) { bits -= 8; out.push((buf >> bits) & 255); }
        }
        return String.fromCharCode.apply(null, out);
    }
    r.push(unb64(b64(bytesOf("round trip ok"))), unb64("TWFu"));
    function rle(s) { var out = "", i = 0; while (i < s.length) { var j = i; while (j < s.length && s[j] === s[i]) j++; out += (j - i) + s[i]; i = j; } return out; }
    function unrle(s) { return s.replace(/(\d+)(.)/g, function (_, n, c) { return c.repeat(+n); }); }
    r.push(rle("aaabccddddd"), unrle(rle("aaabccddddd")), rle(""), rle("abc"));
    function isPal(s) { s = s.toLowerCase().replace(/[^a-z0-9]/g, ""); return s === s.split("").reverse().join(""); }
    r.push(isPal("A man, a plan, a canal: Panama"), isPal("hello"), isPal(""), "stressed".split("").reverse().join(""));
    function words(s) { var m = {}; s.toLowerCase().split(/\W+/).forEach(function (w) { if (w) m[w] = (m[w] || 0) + 1; }); return Object.keys(m).sort().map(function (k) { return k + m[k]; }).join(); }
    r.push(words("The cat and the hat. The END, the end!"));
    function caesar(s, k) { return s.replace(/[a-z]/gi, function (c) { var base = c <= "Z" ? 65 : 97; return String.fromCharCode((c.charCodeAt(0) - base + k + 26) % 26 + base); }); }
    r.push(caesar("Hello, World!", 3), caesar(caesar("Hello, World!", 3), -3));
    function levenshtein(a, b) { var d = []; for (var i = 0; i <= a.length; i++) { d[i] = [i]; } for (var j = 1; j <= b.length; j++) d[0][j] = j; for (i = 1; i <= a.length; i++) for (j = 1; j <= b.length; j++) d[i][j] = Math.min(d[i - 1][j] + 1, d[i][j - 1] + 1, d[i - 1][j - 1] + (a[i - 1] === b[j - 1] ? 0 : 1)); return d[a.length][b.length]; }
    r.push(levenshtein("kitten", "sitting"), levenshtein("", "abc"), levenshtein("flaw", "lawn"), levenshtein("intention", "execution"));
    function lcs(a, b) { var t = []; for (var i = 0; i <= a.length; i++) { t[i] = []; for (var j = 0; j <= b.length; j++) t[i][j] = i && j ? (a[i - 1] === b[j - 1] ? t[i - 1][j - 1] + 1 : Math.max(t[i - 1][j], t[i][j - 1])) : 0; } return t[a.length][b.length]; }
    r.push(lcs("AGGTAB", "GXTXAYB"), lcs("abcdef", "acf"));
    function toBin(n) { var s = ""; do { s = (n & 1) + s; n >>>= 1; } while (n); return s; }
    r.push(toBin(0), toBin(5), toBin(255), toBin(-1).length, [0, 1, 10, 255, 4096].map(function (n) { return toBin(n) === n.toString(2); }).join());
    var csv = "name,age\n\"Smith, J\",42\nDoe,7\n";
    var rows = csv.trim().split("\n").map(function (line) { var cells = [], cur = "", q = false; for (var i = 0; i < line.length; i++) { var c = line[i]; if (c === "\"") q = !q; else if (c === "," && !q) { cells.push(cur); cur = ""; } else cur += c; } cells.push(cur); return cells; });
    r.push(JSON.stringify(rows));
    var tpl = "Hi {name}, you are {age}. {missing}";
    r.push(tpl.replace(/\{(\w+)\}/g, function (m, k) { return { name: "Bo", age: 7 }[k] === undefined ? m : { name: "Bo", age: 7 }[k]; }));
    var camel = "some_snake_case_name".replace(/_(\w)/g, function (_, c) { return c.toUpperCase(); });
    var snake = "someCamelCaseName".replace(/[A-Z]/g, function (c) { return "_" + c.toLowerCase(); });
    r.push(camel, snake, "  padded  ".trim().length, "a-b-c".split("-").map(function (p) { return p.toUpperCase(); }).join("+"));
    var big = [];
    for (var i = 0; i < 300; i++)
        big.push(String.fromCharCode(97 + i % 26) + i);
    var joined = big.join(";");
    r.push(joined.length, joined.split(";").length, joined.indexOf("z25"), joined.lastIndexOf("a"), crc(joined));
    function crc(s) { var h = 0; for (var i = 0; i < s.length; i++) h = (h * 31 + s.charCodeAt(i)) | 0; return h; }
    return r;
}
var hot = 40;
