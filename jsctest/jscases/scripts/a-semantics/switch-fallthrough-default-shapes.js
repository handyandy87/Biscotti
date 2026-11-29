function test() {
    var r = [];
    function sw(v) {
        var out = [];
        switch (v) {
        case 1:
            out.push("one");
        case 2:
            out.push("two");
            break;
        default:
            out.push("default");
        case 3:
            out.push("three");
            break;
        case 4:
            out.push("four");
        }
        return out.join();
    }
    r.push([0, 1, 2, 3, 4, 5, "1", null, undefined, NaN].map(sw).join("|"));
    function sw2(v) {
        switch (v) {
        default:
            return "d";
        case 1:
            return "1";
        }
    }
    function sw3(v) {
        var s = "";
        switch (v) {
        case 1:
        case 2:
        case 3:
            s += "low";
            break;
        case 4:
        case 5:
            s += "mid";
        case 6:
            s += "-six";
            break;
        }
        return s;
    }
    function sw4(v) {
        var s = "";
        switch (v) {
        case "a":
            s = "A";
            break;
        case "b":
        case "c":
            s = "BC";
            break;
        case "":
            s = "empty";
            break;
        case "10":
            s = "ten-str";
            break;
        case 10:
            s = "ten-num";
            break;
        case true:
            s = "true";
            break;
        case null:
            s = "null";
            break;
        case undefined:
            s = "undef";
            break;
        case NaN:
            s = "nan";
            break;
        case 0:
            s = "zero";
            break;
        }
        return s;
    }
    r.push([0, 1, 2, 3, 4, 5, 6, 7].map(sw2).join(), [0, 1, 2, 3, 4, 5, 6, 7].map(sw3).join(), ["a", "b", "c", "", "10", 10, true, 1, null, undefined, NaN, 0, -0, "0", false, "x", {}, [], new String("a")].map(sw4).join());
    var order = [];
    function t(n) { order.push(n); return n; }
    switch (t(2)) {
    case t(1):
        order.push("c1");
        break;
    case t(2):
        order.push("c2");
    case t(3):
        order.push("c3");
        break;
    case t(4):
        order.push("c4");
    }
    r.push(order.join());
    order = [];
    switch (t(9)) {
    case t(1):
    case t(2):
        break;
    default:
        order.push("def");
    case t(3):
        order.push("c3");
    }
    r.push(order.join());
    function dense(n) {
        switch (n) {
        case 0: return "z0"; case 1: return "z1"; case 2: return "z2"; case 3: return "z3"; case 4: return "z4"; case 5: return "z5"; case 6: return "z6"; case 7: return "z7"; case 8: return "z8"; case 9: return "z9";
        case 10: return "z10"; case 11: return "z11"; case 12: return "z12"; case 13: return "z13"; case 14: return "z14"; case 15: return "z15";
        case 17: return "z17"; case 18: return "z18";
        default: return "dflt";
        }
    }
    var dres = [];
    for (var i = -2; i < 22; i++)
        dres.push(dense(i));
    r.push(dres.join(), dense(3.5), dense("3"), dense(NaN), dense(-0), dense(2 ** 32 + 3));
    function sparse(n) {
        switch (n) {
        case 1: return "a";
        case 1000: return "b";
        case 1000000: return "c";
        case -5: return "d";
        case 2147483647: return "e";
        case -2147483648: return "f";
        case 4294967296: return "g";
        case 0.5: return "h";
        case -0: return "zero";
        default: return "none";
        }
    }
    r.push([1, 1000, 1000000, -5, 2147483647, -2147483648, 4294967296, 0.5, 0, -0, 2, "1", 1e6].map(sparse).join());
    function chars(c) {
        switch (c) {
        case "a": case "e": case "i": case "o": case "u": return "vowel";
        case " ": return "space";
        case "0": case "1": case "2": case "3": case "4": case "5": case "6": case "7": case "8": case "9": return "digit";
        default: return "other";
        }
    }
    var counts = {};
    var text = "hello world 123 aeiou xyz";
    for (var i = 0; i < text.length; i++) {
        var k = chars(text[i]);
        counts[k] = (counts[k] || 0) + 1;
    }
    r.push(JSON.stringify(counts));
    var empty = 0;
    switch (1) {}
    switch (1) { default: }
    switch (1) { case 1: }
    switch (empty++) { case 0: empty += 10; case 1: empty += 100; }
    r.push(empty);
    var objs = [{}, {}];
    function byObj(o) { switch (o) { case objs[0]: return "first"; case objs[1]: return "second"; default: return "other"; } }
    r.push(byObj(objs[0]), byObj(objs[1]), byObj({}));
    function sym(s) { switch (s) { case Symbol.iterator: return "iter"; default: return "no"; } }
    r.push(sym(Symbol.iterator), sym(Symbol("x")));
    return r;
}
var hot = 60;
