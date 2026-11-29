function test() {
    var r = [];
    function t(args, init) {
        var a = (init || [0, 1, 2, 3, 4, 5]).slice();
        var removed = Array.prototype.splice.apply(a, args);
        return a.join("") + "/" + removed.join("") + "/" + a.length;
    }
    var shapes = [[0], [2], [-2], [10], [-10], [0, 0], [0, 1], [2, 0, "a"], [2, 2, "a", "b", "c"], [2, 3, "a"], [-1, 1, "x", "y"], [1, 100], [1, -1], [6, 0, "end"], [0, 6], [0, undefined], [undefined, 2], [NaN, 1, "n"], [1.9, 1.9, "f"], [Infinity], [-Infinity, 1], ["1", "2", "s"], [], [2, 0, "a", "b", "c", "d", "e", "f", "g"]];
    for (var i = 0; i < shapes.length; i++)
        r.push(t(shapes[i]));
    r.push(t([1, 1, "x"], [1, , 3]), t([1, 2], [1, , , 4]), t([0, 1], []));
    var a = [1, 2, 3];
    var res = a.splice(1, 1);
    r.push(res, a, a.splice(), a.splice(0, 0), a);
    var big = [];
    for (var i = 0; i < 50; i++)
        big.push(i);
    big.splice(10, 30, "a", "b");
    big.splice(5, 0, 1, 2, 3, 4, 5, 6, 7, 8);
    r.push(big.length, big.join(","));
    var like = { length: 4, 0: "a", 1: "b", 2: "c", 3: "d" };
    var rem = Array.prototype.splice.call(like, 1, 2, "X");
    r.push(rem, like.length, like[0], like[1], like[2], 3 in like);
    var sp = [1, 2, 3, 4, 5].toSpliced ? [1, 2, 3, 4, 5].toSpliced(1, 2, "x") : "";
    r.push(sp);
    return r;
}
var hot = 60;
