function test() {
    var r = [];
    try {
        throw new Error("boom");
    } catch (e) {
        var fromCatch = function () { return e.message; };
        var e2 = e.message + "!";
    }
    r.push(fromCatch(), e2, typeof e);
    var caught = [];
    for (var i = 0; i < 3; i++) {
        try {
            throw i;
        } catch (err) {
            caught.push(function () { return err * 10; });
        }
    }
    r.push(caught.map(function (f) { return f(); }));
    function params(a, b) {
        var getA = function () { return a; };
        a = 5;
        arguments[1] = 77;
        return [getA(), b, arguments.length, arguments[0]];
    }
    r.push(params(1, 2), params(1), params());
    function strictParams(a) {
        "use strict";
        a = 9;
        return [arguments[0], arguments.length];
    }
    r.push(strictParams(1));
    function defaults(a, b = a + 1, c = function () { return a + b; }) {
        a = 100;
        return [b, c(), arguments.length];
    }
    r.push(defaults(1), defaults(1, 5));
    function defaultsScope(x, f = function () { return x; }) {
        var x = 2;
        return [x, f()];
    }
    r.push(defaultsScope(1));
    function rest(a, ...more) {
        return [a, more, arguments.length, function () { return more.length + arguments.length; }(1, 2, 3)];
    }
    r.push(rest(1, 2, 3, 4));
    function arrowArgs() {
        var f = () => arguments[0] + arguments.length;
        return f(100);
    }
    r.push(arrowArgs(1, 2, 3));
    function blockFn(flag) {
        var res = [];
        res.push(typeof inner);
        if (flag) {
            function inner() { return "yes"; }
        }
        res.push(typeof inner);
        {
            function blk() { return 1; }
        }
        res.push(typeof blk);
        return res;
    }
    r.push(blockFn(true), blockFn(false));
    function sloppyHoist() {
        var res = [typeof later];
        {
            function later() { return 2; }
        }
        return res.concat(typeof later, later());
    }
    r.push(sloppyHoist());
    var shadow = "outer";
    function sh1() {
        var shadow = "mid";
        function sh2() {
            var res = [shadow];
            {
                let shadow = "block";
                res.push(shadow);
                {
                    let shadow2 = shadow + "2";
                    res.push(shadow2);
                }
            }
            res.push(shadow);
            return res;
        }
        return sh2();
    }
    r.push(sh1(), shadow);
    var viaArgs = (function () { return Array.prototype.map.call(arguments, function (x) { return x * 2; }); })(1, 2, 3);
    r.push(viaArgs);
    var cb = [];
    (function (n) {
        for (var i = 0; i < n; i++)
            cb.push(function () { return arguments.length + i; });
    })(3);
    r.push(cb.map(function (f) { return f(1, 2); }));
    return r;
}
var hot = 80;
