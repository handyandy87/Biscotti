var hot = 300;

function A() { this.v = 1; return { v: 2 }; }
function B() { this.v = 1; return 5; }
function C() { this.v = 1; return null; }
function D() { this.v = 1; return function () { return 9; }; }

function test() {
    var s = 0;
    var types = [];
    for (var i = 0; i < 60; i++) {
        var a = new A(), b = new B(), c = new C(), d = new D();
        s += a.v * 1 + b.v * 10 + c.v * 100 + (typeof d === "function" ? d() : 0) * 1000;
        if (i === 0)
            types.push(a instanceof A, b instanceof B, c instanceof C, d instanceof D, typeof d);
    }
    return [s, types];
}
