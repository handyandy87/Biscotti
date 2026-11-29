var hot = 300;

function K() {}
K.prototype.f = function () { return 7; };

function call(o) {
    return o.f();
}

function test() {
    var o = new K();
    var s = 0, errs = 0, kind = "";
    for (var i = 0; i < 60; i++) {
        if (i === 40)
            delete K.prototype.f;
        try {
            s += call(o);
        } catch (e) {
            errs++;
            kind = e.constructor.name;
        }
    }
    K.prototype.f = function () { return 7; };
    return [s, errs, kind, call(o)];
}
