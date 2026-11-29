var hot = 200;

function A() { this.n = 1; }
A.prototype.get = function () { return this.n; };
function B() { this.m = 0; this.n = 2; }
B.prototype.get = function () { return this.n * 10; };
function C() { this.n = 3; }
C.prototype = Object.create(A.prototype);
C.prototype.get = function () { return this.n * 100; };
var lit = { n: 4, get: function () { return -this.n; } };

function call(o) {
    return o.get();
}

function test() {
    var objs = [new A(), new B(), new C(), lit];
    var s = 0, e = [], l = [];
    for (var i = 0; i < 100; i++) {
        var v = call(objs[i % 4]);
        s += v;
        if (i < 4) e.push(v);
        if (i >= 96) l.push(v);
    }
    return [s, e.join() === l.join(), e.join()];
}
