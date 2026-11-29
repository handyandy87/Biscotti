function test() {
    var r = [];
    var vals = [0, -0, 1, "0", "", "1", "a", null, undefined, NaN, true, false, [], [0], [1, 2], {}, "1,2", 1n, "0x10", 16];
    var eq = [], seq = [], lt = [];
    for (var i = 0; i < vals.length; i++) {
        var row = "", srow = "", lrow = "";
        for (var j = 0; j < vals.length; j++) {
            row += vals[i] == vals[j] ? "1" : "0";
            srow += vals[i] === vals[j] ? "1" : "0";
            lrow += vals[i] < vals[j] ? "1" : vals[i] >= vals[j] ? "0" : "n";
        }
        eq.push(row);
        seq.push(srow);
        lt.push(lrow);
    }
    r.push(eq.join("|"), seq.join("|").length, lt.join("|"));
    r.push(null == undefined, null == 0, null >= 0, null > 0, undefined == 0, undefined >= 0, NaN != NaN, [] == false, [] == ![], [0] == false, [1] == true, "" == 0, "0" == false, "false" == false, {} == "[object Object]", [1, 2] == "1,2", new String("a") == "a", new String("a") == new String("a"), 1 == "1.0", "1e0" == 1, " 1 " == 1, "\n" == 0, "0x1" == 1, true == "1", true == "true");
    var calls = [];
    var o1 = { valueOf: function () { calls.push("v1"); return 1; }, toString: function () { calls.push("s1"); return "x"; } };
    var o2 = { valueOf: function () { calls.push("v2"); return {}; }, toString: function () { calls.push("s2"); return "2"; } };
    r.push(o1 + 1, o1 + "", `${o1}`, o1 * 2, o1 == 1, o1 < 2, String(o1), o2 + 1, o2 * 1, o2 == 2, [o1, o2].join(), calls.join());
    var d = new Date(5);
    r.push(d == d.toString(), d + 1 === d.toString() + "1", d - 1, d > 4, d == 5, +d);
    var arrs = [[], [1], [[2]], [null], [undefined], [[]], [1, [2, 3]]];
    r.push(arrs.map(function (a) { return String(a) + ":" + (+a); }).join("|"));
    r.push("b" > "a", "B" > "a", "10" > "9", 10 > "9", "10" > 9, "abc" < "abd", [10] > [9], [2] > [10], null + 1, undefined + 1, true + true, "3" - 1, "3" + 1, "3" * "4", "a" - 1, [] + [], [] + {}, [1] + [2], {} + [], 1 + null, "1" + null, 1 + undefined, "5" - - "2", "5" + + "2", +"", +" ", +"\n", -"", typeof -"", 1 / "", 1 / "0", "" - 0);
    r.push(!!"0", !!"", !!" ", !!NaN, !![], !!{}, !!-0, !!0n, !!1n, !!null, !!function () {}, !!Symbol(), !!new Boolean(false), !!document_all_like());
    function document_all_like() { return undefined; }
    r.push(Object.is(NaN, 0 / 0), Object.is(0, -0), [NaN].includes(NaN), [NaN].indexOf(NaN), isNaN("abc"), Number.isNaN("abc"), isNaN(undefined), isNaN(null), isNaN([]), isNaN({}), isNaN(""), isNaN(" "), isNaN("1e5"));
    return r;
}
var hot = 20;
