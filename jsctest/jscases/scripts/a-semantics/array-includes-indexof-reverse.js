function test() {
    var r = [];
    var a = [NaN, 0, -0, "0", null, undefined, 1, "a", NaN];
    r.push(a.includes(NaN), a.indexOf(NaN), a.lastIndexOf(NaN), a.includes(-0), a.indexOf(-0), a.indexOf(0), [-0].indexOf(0), [0].includes(-0), [0].lastIndexOf(-0), a.includes("0"), a.includes(undefined), [, ].includes(undefined), [, ].indexOf(undefined), a.includes(null), a.indexOf("1"));
    var idx = [undefined, 0, 1, 2, 8, 9, -1, -3, -100, 100, 1.5, NaN, Infinity, -Infinity];
    var x = [], y = [], z = [];
    for (var i = 0; i < idx.length; i++) {
        x.push(a.includes(NaN, idx[i]));
        y.push(a.indexOf(1, idx[i]));
        z.push(a.lastIndexOf(NaN, idx[i]));
    }
    r.push(x.join(), y.join(), z.join());
    var o = {};
    var arr = [o, {}, o];
    r.push(arr.indexOf(o), arr.lastIndexOf(o), arr.includes({}), [[1]].indexOf([1]), [1, 2, 3].indexOf(2, -1), [1, 2, 3].lastIndexOf(2, -2), [1, 2, 3].lastIndexOf(3, -5));
    r.push([].reverse(), [1].reverse(), [1, 2].reverse(), [1, 2, 3].reverse(), [1, 2, 3, 4].reverse(), [, 1, , 2].reverse().length, Object.keys([, 1, , 2, 3].reverse()).join());
    var like = { length: 3, 0: "a", 2: "c" };
    Array.prototype.reverse.call(like);
    r.push(like[0], 1 in like, like[2]);
    var big = [];
    for (var i = 0; i < 101; i++)
        big.push(i);
    big.reverse();
    r.push(big[0], big[50], big[100], big.length);
    var tr = [1, 2, 3].toReversed ? [1, 2, 3].toReversed() : "";
    r.push(tr);
    r.push(Array.prototype.includes.call("abc", "b"), Array.prototype.indexOf.call({ length: 3, 1: "x" }, "x"), Array.prototype.includes.call({ length: 2 ** 53 }, 1, 2 ** 53 - 2));
    return r;
}
var hot = 60;
