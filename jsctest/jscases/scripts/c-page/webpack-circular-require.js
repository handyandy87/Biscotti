var hot = 60;

function test() {
    var log = [];
    var cache = {};
    var modules = {
        a: function (module, exports, require) {
            log.push("a start");
            exports.early = "a-early";
            var b = require("b");
            log.push("a sees b.done=" + b.done);
            exports.late = "a-late";
            exports.done = true;
            log.push("a end");
        },
        b: function (module, exports, require) {
            log.push("b start");
            var a = require("a");
            log.push("b sees a.early=" + a.early + " a.late=" + a.late + " a.done=" + a.done);
            exports.done = true;
            exports.fromA = a;
            log.push("b end");
        },
        c: function (module, exports, require) {
            var d = require("d");
            module.exports = function () { return "c(" + d.name() + ")"; };
            log.push("c end");
        },
        d: function (module, exports, require) {
            var cRef = require("c");
            exports.name = function () { return typeof cRef + "/" + typeof require("c"); };
            log.push("d end");
        }
    };
    function require(id) {
        if (cache[id])
            return cache[id].exports;
        var m = cache[id] = { exports: {} };
        modules[id](m, m.exports, require);
        return m.exports;
    }
    var a = require("a");
    var b = require("b");
    var r = [log.join(";"), a.late, b.fromA === a, Object.keys(a).join(","), Object.keys(b).join(",")];
    log.length = 0;
    var c = require("c");
    r.push(typeof c, c(), log.join(";"));
    var d = require("d");
    r.push(d.name(), Object.keys(cache).sort().join(""));
    var depth = 0;
    var chain = {};
    for (var i = 0; i < 300; i++) {
        (function (i) {
            chain["m" + i] = function (module, exports, req) {
                exports.v = i === 299 ? 1 : req("m" + (i + 1)).v + 1;
            };
        })(i);
    }
    var cache2 = {};
    function req2(id) {
        if (cache2[id])
            return cache2[id].exports;
        var m = cache2[id] = { exports: {} };
        chain[id](m, m.exports, req2);
        return m.exports;
    }
    r.push(req2("m0").v);
    return r;
}
