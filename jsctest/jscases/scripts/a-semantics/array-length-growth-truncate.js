function test() {
    var r = [];
    var a = [1, 2, 3, 4, 5];
    a.length = 2;
    r.push(a, a.length, a[3]);
    a.length = 4;
    r.push(a, 3 in a, Object.keys(a));
    a[10] = "x";
    r.push(a.length, a.indexOf("x"));
    a.length = 0;
    r.push(a, a.length);
    var b = [];
    b[1000000] = 1;
    r.push(b.length, Object.keys(b).length);
    b[4294967295] = 2;
    r.push(b.length, b[4294967295], Object.keys(b).length);
    try { b.length = -1; } catch (e) { r.push(e.constructor.name); }
    try { b.length = 1.5; } catch (e) { r.push(e.constructor.name); }
    try { new Array(-1); } catch (e) { r.push(e.constructor.name); }
    try { new Array(4294967296); } catch (e) { r.push(e.constructor.name); }
    r.push(new Array(3).length, new Array("3").length, new Array(1, 2).length, Array(0).length, Array.of(7).length, Array.of(3).length);
    var c = [];
    for (var i = 0; i < 100; i++)
        c.push(i);
    c.length = 50;
    c.push("e");
    r.push(c.length, c[49], c[50], c.pop(), c.length);
    var d = [1, 2, 3];
    d.length = "2";
    r.push(d.slice(), d.length);
    d.length = 2 ** 32 - 1;
    r.push(d.length);
    var e = [];
    e["2"] = "a";
    e["02"] = "b";
    e[1.5] = "c";
    e[-1] = "d";
    r.push(e.length, Object.keys(e));
    var f = [1, 2, 3];
    Object.defineProperty(f, "length", { writable: false });
    try { "use strict"; f.push(4); } catch (err) { r.push(err.constructor.name); }
    r.push(f.length, f[3]);
    f[3] = 9;
    r.push(f.length, f[3]);
    var g = [0, 1, 2];
    var big = [];
    for (var i = 0; i < 20; i++)
        big[i * 3] = i;
    r.push(big.length, big.filter(function () { return true; }).length);
    return r;
}
var hot = 60;
