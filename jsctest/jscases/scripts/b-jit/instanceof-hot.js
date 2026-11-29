var hot = 200;

function A() {}
function B() {}
B.prototype = Object.create(A.prototype);
class C extends B {}

function test() {
    var objs = [new A(), new B(), new C(), {}, [], function () {}, null, 5, "s", Object.create(null)];
    var s = 0;
    var row = [];
    for (var i = 0; i < 100; i++) {
        var v = objs[i % objs.length];
        s += (v instanceof A ? 1 : 0) + (v instanceof B ? 2 : 0) + (v instanceof C ? 4 : 0) + (v instanceof Object ? 8 : 0) + (v instanceof Array ? 16 : 0) + (v instanceof Function ? 32 : 0);
        if (i < 10)
            row.push((v instanceof A ? 1 : 0) + (v instanceof Object ? 8 : 0));
    }
    var o = new C();
    var before = o instanceof A;
    Object.setPrototypeOf(o, Object.prototype);
    return [s, row.join(), before, o instanceof A];
}
