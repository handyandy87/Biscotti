function test() {
    var r = [];
    var s = "0123456789";
    var idx = [0, 1, 3, 5, 9, 10, 11, -1, -3, -10, -11, 2.7, -2.7, NaN, Infinity, -Infinity, undefined, null, "4", true];
    var a = [], b = [], c = [];
    for (var i = 0; i < idx.length; i++) {
        for (var j = 0; j < idx.length; j += 3) {
            a.push(s.slice(idx[i], idx[j]));
            b.push(s.substring(idx[i], idx[j]));
            c.push(s.substr(idx[i], idx[j]));
        }
    }
    r.push(a.join("|"), b.join("|"), c.join("|"));
    r.push(s.slice(), s.slice(undefined, undefined), s.substring(), s.substr(), s.substring(5, 2), s.slice(5, 2), s.substr(-3), s.substr(-3, 2), s.substr(2, -1), s.slice(-3, -1), s.slice(3, -3));
    var t = "\u00e9a\u20ac" + "xyz";
    r.push(t.slice(1, 3), t.substring(2, 0), t.substr(-4, 2), t.slice(-2).length);
    r.push("".slice(0, 5), "".substring(3), "".substr(1), "ab".slice(1, 100), "abc".slice(-100, 2));
    return r;
}
var hot = 40;
