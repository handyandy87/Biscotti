var hot = 60;

function makeRuntime(modules) {
    var cache = {};
    var runs = [];
    function req(id) {
        var c = cache[id];
        if (c !== undefined)
            return c.exports;
        var m = cache[id] = { id: id, loaded: false, exports: {} };
        runs.push(id);
        modules[id].call(m.exports, m, m.exports, req);
        m.loaded = true;
        return m.exports;
    }
    req.d = function (exports, defs) {
        for (var k in defs) {
            if (Object.prototype.hasOwnProperty.call(defs, k) && !Object.prototype.hasOwnProperty.call(exports, k))
                Object.defineProperty(exports, k, { enumerable: true, get: defs[k] });
        }
    };
    req.r = function (exports) {
        Object.defineProperty(exports, "__esModule", { value: true });
    };
    req.n = function (m) {
        var getter = m && m.__esModule ? function () { return m["default"]; } : function () { return m; };
        req.d(getter, { a: getter });
        return getter;
    };
    req.runs = runs;
    req.cache = cache;
    return req;
}

function test() {
    var counter = 0;
    var modules = {
        0: function (module, exports, require) {
            var math = require(1);
            var fmt = require("fmt");
            var useDefault = require.n(require(2));
            var cjsDefault = require.n(require("cjs"));
            module.exports = {
                total: math.add(math.mul(3, 4), 5),
                text: fmt.pad(String(math.counter()), 5),
                dflt: useDefault.a(),
                cjs: cjsDefault.a.name
            };
        },
        1: function (module, exports, require) {
            require.r(exports);
            var n = 0;
            require.d(exports, {
                add: function () { return add; },
                mul: function () { return mul; },
                counter: function () { return counter; }
            });
            function add(a, b) { return a + b; }
            function mul(a, b) { return a * b; }
            function counter() { return ++n; }
        },
        2: function (module, exports, require) {
            require.r(exports);
            require.d(exports, { "default": function () { return fn; } });
            function fn() { return "default:" + require(1).add(1, 2); }
        },
        fmt: function (module, exports, require) {
            exports.pad = function (s, n) {
                while (s.length < n)
                    s = "0" + s;
                return s;
            };
            exports.version = 3;
        },
        cjs: function (module, exports, require) {
            module.exports = { name: "plain-cjs", version: 1 };
        }
    };
    var req = makeRuntime(modules);
    var out = req(0);
    var again = req(0);
    var keys = [];
    for (var k in req.cache)
        keys.push(k + ":" + req.cache[k].loaded);
    var m1 = req(1);
    var desc = Object.getOwnPropertyDescriptor(m1, "add");
    var r = [out.total, out.text, out.dflt, out.cjs, again === out, req.runs.join(","), keys.join("|"),
        m1.__esModule, typeof desc.get, desc.enumerable, Object.keys(m1).join(","), req(1).counter(), req(1).counter()];
    var thrown = "";
    try {
        req("missing");
    } catch (e) {
        thrown = e instanceof TypeError ? "TypeError" : "other";
    }
    r.push(thrown, req.runs.length);
    return r;
}
