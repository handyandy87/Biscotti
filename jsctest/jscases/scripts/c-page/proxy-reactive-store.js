var hot = 60;

function reactive(target, log, path) {
    path = path || "";
    return new Proxy(target, {
        get: function (t, k, recv) {
            var v = Reflect.get(t, k, recv);
            if (typeof k === "symbol")
                return v;
            log.push("get " + path + "." + k);
            if (v !== null && typeof v === "object")
                return reactive(v, log, path + "." + k);
            return v;
        },
        set: function (t, k, v, recv) {
            var had = Object.prototype.hasOwnProperty.call(t, k);
            var old = t[k];
            var ok = Reflect.set(t, k, v, recv);
            if (!had || old !== v)
                log.push((had ? "set " : "add ") + path + "." + String(k) + "=" + (typeof v === "object" ? "obj" : v));
            return ok;
        },
        deleteProperty: function (t, k) {
            log.push("del " + path + "." + k);
            return Reflect.deleteProperty(t, k);
        },
        has: function (t, k) {
            log.push("has " + path + "." + String(k));
            return Reflect.has(t, k);
        },
        ownKeys: function (t) {
            log.push("keys " + path);
            return Reflect.ownKeys(t);
        }
    });
}

function test() {
    var log = [];
    var raw = { count: 1, user: { name: "a", tags: ["x"] }, list: [1, 2, 3] };
    var s = reactive(raw, log);
    var r = [];
    s.count++;
    s.count = 2;
    s.user.name = "b";
    s.user.tags.push("y");
    s.extra = { deep: true };
    s.extra.deep = false;
    delete s.count;
    r.push("count" in s, "nope" in s, Object.keys(s).join(","), raw.user.tags.join(""), JSON.stringify(raw));
    r.push(s.list.map(function (x) { return x * 2; }).join(","), s.list.length, Array.isArray(s.list));
    r.push(log.length, log.slice(0, 12).join(";"));
    var counts = {};
    log.forEach(function (l) { var k = l.split(" ")[0]; counts[k] = (counts[k] || 0) + 1; });
    r.push(Object.keys(counts).sort().map(function (k) { return k + counts[k]; }).join(","));
    var frozen = new Proxy({}, { set: function () { return false; }, defineProperty: function () { return false; } });
    var ok = Reflect.set(frozen, "a", 1);
    var threw = "";
    try { (function () { "use strict"; frozen.a = 1; })(); } catch (e) { threw = e instanceof TypeError ? "TypeError" : "other"; }
    var revoc = Proxy.revocable({ a: 1 }, {});
    revoc.revoke();
    var rv = "";
    try { revoc.proxy.a; } catch (e) { rv = e instanceof TypeError ? "TypeError" : "other"; }
    r.push(ok, threw, rv);
    var sum = 0;
    var big = reactive({ n: 0 }, []);
    for (var i = 0; i < 300; i++) {
        big.n += i;
        sum += big.n & 7;
    }
    r.push(sum, big.n);
    return r;
}
