function test() {
    var r = [];
    var m = /(\d+)-(\d+)?-(x)?/.exec("a 12-- b");
    r.push(m.length, m[0], m[1], m[2], m[3], m.index, m.input, Object.keys(m).join());
    var named = /(?<year>\d{4})-(?<mon>\d\d)(?:-(?<day>\d\d))?/.exec("on 2024-05 ok");
    r.push(named.groups.year, named.groups.mon, named.groups.day, Object.keys(named.groups).join(), named.index);
    var g = /a(\d)/g;
    var out = [];
    var mm;
    while ((mm = g.exec("a1 a2 b a3")) !== null)
        out.push(mm[1] + "@" + mm.index + "/" + g.lastIndex);
    r.push(out.join(), g.lastIndex);
    var sticky = /foo/y;
    sticky.lastIndex = 3;
    r.push(sticky.test("barfoo"), sticky.lastIndex, sticky.test("barfoo"), sticky.lastIndex);
    var gt = /x/g;
    r.push(gt.test("xx"), gt.lastIndex, gt.test("xx"), gt.lastIndex, gt.test("xx"), gt.lastIndex);
    r.push("a1b22c333".match(/\d+/g), "abc".match(/x/g), "abc".match(/x/), "abc".match(/(b)(c)?/).length, "aBc".match(/b/i).index, "line1\nline2".match(/^line\d$/m)[0], "a\nb".match(/a.b/s) !== null, "a\nb".match(/a.b/) === null);
    r.push([..."a1b2".matchAll(/[a-z](\d)/g)].map(function (x) { return x[0] + x[1] + x.index; }).join(), "abc".search(/c/), "abc".search(/z/), "a-b_c".split(/[-_]/).join("|"));
    r.push(/(?<=\$)\d+/.exec("cost $42")[0], /(?<!\$)\b\d+/.exec("cost $42 or 17")[0], /\d+(?=%)/.exec("50% of 30")[0], /\d+(?!%)\b/.exec("50% of 30")[0], /(a)\1/.test("aa"), /(?<n>a)\k<n>/.test("aa"), /^(?:(a)|b)*$/.exec("ab")[1], /(a*)*/.exec("b")[0].length, /(z)((a+)?(b+)?(c))*/.exec("zaacbbbcac").join());
    r.push(/\u{1F600}/u.test("\ud83d\ude00"), /^.$/u.test("\ud83d\ude00"), /^.$/.test("\ud83d\ude00"), /\p{L}+/u.exec("abc1")[0], /[\u{1F600}-\u{1F64F}]/u.test("\ud83d\ude01"), "\ud83d\ude00".match(/./gu).length, "\ud83d\ude00".match(/./g).length, /\w+/.exec("caf\u00e9")[0], /\bfoo\b/.test("a foo b"), /[^\W\d]+/.exec("12ab34")[0], /\s+/.exec("a \t\n\u00a0\u2003b")[0].length);
    r.push(/a{2,3}/.exec("aaaa")[0], /a{2,3}?/.exec("aaaa")[0], /a+?b/.exec("aaab")[0], /.*?(\d)/.exec("ab1c2")[1], /(a|ab)(c|bcd)(d*)/.exec("abcd").join(), /^(?:a|ab)+$/.test("aabab"), /[a-c-e]/.test("-"), /[\]]/.test("]"), /[^]/.test("\n"), /[]/.test("a"), /\//.source, new RegExp("a/b").source, String(new RegExp("\n")), /x/gi.flags, /x/dgimsuy.flags, new RegExp(/a/g, "i").flags, (function () { try { return RegExp("["); } catch (e) { return e.constructor.name; } })());
    return r;
}
var hot = 40;
