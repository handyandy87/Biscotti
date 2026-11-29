function test() {
    var r = [];
    r.push(2 ** 10, 2 ** 31, 2 ** 32, 2 ** 53, 2 ** 62, 2 ** 64, 3 ** 20, 7 ** 2, 10 ** 15, 10 ** 22, 10 ** 21, (-2) ** 3, (-2) ** 2, (-2) ** 31, (-2) ** 32);
    r.push(2 ** 0, 0 ** 0, NaN ** 0, 1 ** Infinity, 1 ** NaN, 0 ** -1, (-0) ** -1, (-0) ** -2, 2 ** -1, 2 ** -2, 4 ** 0.5, 9 ** 0.5, 2 ** 0.5 * 2 ** 0.5 > 1.99999);
    r.push(Math.pow(2, 10), Math.pow(-3, 3), Math.pow(10, 3), Math.pow(2, 52), Math.pow(5, 5), Math.pow(1.5, 2), Math.pow(0.5, 3), Math.pow(2, 1023), Math.pow(2, 1024), Math.pow(-8, 1 / 3));
    r.push(2 ** 3 ** 2, (2 ** 3) ** 2, -(2 ** 2), 2 ** -(2));
    var b = 3;
    b **= 4;
    var e = 2;
    var p = 1;
    for (var i = 0; i < 20; i++)
        p *= e ** i % 1000;
    r.push(b, p > 0);
    var t = [];
    for (var i = 0; i < 12; i++)
        t.push(5 ** i);
    r.push(t.join());
    var u = [];
    for (var i = -3; i < 4; i++)
        u.push(2 ** i);
    r.push(u.join());
    return r;
}
var hot = 100;
