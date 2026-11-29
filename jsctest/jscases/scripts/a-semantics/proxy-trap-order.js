function test() {
    var r = [];
    var log = [];
    var target = { a: 1, b: 2 };
    var handler = {};
    ["get", "set", "has", "deleteProperty", "ownKeys", "getOwnPropertyDescriptor", "defineProperty", "getPrototypeOf", "setPrototypeOf", "isExtensible", "preventExtensions"].forEach(function (name) {
        handler[name] = function () {
            var args = Array.prototype.slice.call(arguments, 1).map(function (a) { return typeof a === "symbol" ? "sym" : typeof a === "object" || typeof a === "function" ? typeof a : String(a); });
            log.push(name + "(" + args.join(",") + ")");
            return Reflect[name].apply(null, arguments);
        };
    });
    var p = new Proxy(target, handler);
    function run(label, f) {
        log = [];
        var v;
        try { v = f(); } catch (e) { v = e.constructor.name; }
        r.push(label + ":" + log.join(" ") + " => " + (typeof v === "object" && v !== null ? JSON.stringify(v) : String(v)));
    }
    run("get", function () { return p.a; });
    run("get-sym", function () { return p[Symbol.iterator]; });
    run("set", function () { p.c = 3; return p.c; });
    run("set-existing", function () { p.a = 10; });
    run("has", function () { return "a" in p; });
    run("delete", function () { return delete p.b; });
    run("keys", function () { return Object.keys(p); });
    run("entries", function () { return Object.entries(p); });
    run("json", function () { return JSON.stringify(p); });
    run("for-in", function () { var ks = []; for (var k in p) ks.push(k); return ks; });
    run("spread", function () { return { ...p }; });
    run("assign-from", function () { return Object.assign({}, p); });
    run("assign-to", function () { return Object.assign(p, { z: 1 }); });
    run("hasOwn", function () { return Object.prototype.hasOwnProperty.call(p, "a"); });
    run("define", function () { return Object.defineProperty(p, "d", { value: 4, configurable: true }); });
    run("gopd", function () { return Object.getOwnPropertyDescriptor(p, "a"); });
    run("getproto", function () { return Object.getPrototypeOf(p) === Object.prototype; });
    run("instanceof", function () { return p instanceof Object; });
    run("setproto", function () { return Object.setPrototypeOf(p, null) === p; });
    run("isExtensible", function () { return Object.isExtensible(p); });
    run("freeze", function () { return Object.isFrozen(Object.freeze(p)); });
    run("getOwnPropertyNames", function () { return Object.getOwnPropertyNames(p); });
    run("toString", function () { return String(p); });
    var arrP = new Proxy([1, 2, 3], handler);
    run("arr-length", function () { return arrP.length; });
    run("arr-push", function () { return arrP.push(4); });
    run("arr-index", function () { return arrP[1]; });
    run("arr-join", function () { return arrP.join("-"); });
    run("arr-map", function () { return Array.prototype.map.call(arrP, function (x) { return x; }).length; });
    run("arr-isArray", function () { return Array.isArray(arrP); });
    var fnP = new Proxy(function () { return 1; }, { apply: function (t, th, args) { log.push("apply"); return Reflect.apply(t, th, args); }, construct: function (t, args, nt) { log.push("construct"); return {}; } });
    run("call", function () { return fnP(1, 2); });
    run("new", function () { return new fnP(); });
    run("typeof", function () { return typeof fnP; });
    return r;
}
var hot = 20;
