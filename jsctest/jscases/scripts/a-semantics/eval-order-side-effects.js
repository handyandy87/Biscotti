function test() {
    var r = [];
    var log = [];
    function t(n, v) { log.push(n); return v === undefined ? n : v; }
    var o = {};
    o[t("k1")] = t("v1");
    var arr = [];
    arr[t(0, 0)] = t("a0", 10);
    r.push(log.join());
    log = [];
    var res = t("a", 1) + t("b", 2) * t("c", 3) - t("d", 4);
    r.push(res, log.join());
    log = [];
    var f = function (a, b, c) { return [a, b, c].join(); };
    var obj = { f: f, g: function () { log.push("g"); return f; } };
    r.push(obj[t("f")](t(1), t(2), t(3)), log.join());
    log = [];
    t("x", false) && t("y");
    t("x2", true) || t("y2");
    t("x3", null) ?? t("y3");
    r.push(log.join());
    log = [];
    var cnt = 0;
    var tgt = { get a() { log.push("get-a"); return 1; }, set a(v) { log.push("set-a" + v); } };
    tgt.a += t("rhs", 5);
    tgt.a++;
    ++tgt.a;
    r.push(log.join());
    log = [];
    var idx = 0;
    var data = [1, 2, 3, 4, 5];
    data[idx++] += data[idx++] * 10;
    data[idx] = idx++;
    r.push(data.join(), idx);
    var a = 1;
    a = a++ + a++;
    var b = 1;
    b += b++ + ++b;
    var c = 5;
    c = c-- - --c;
    r.push(a, b, c);
    var x = { v: 1 };
    var y = x;
    x.v = (x = { v: 2 }).v + 10;
    r.push(x.v, y.v);
    var p = 1;
    var q = (p = 2) + p;
    var s = p + (p = 5);
    r.push(q, s, p);
    log = [];
    function ctx() { log.push("ctx"); return { m: function () { log.push("m"); return this; } }; }
    ctx().m().m();
    r.push(log.join());
    log = [];
    var objDef = { [t("ka")]: t("va"), [t("kb")]: t("vb"), get [t("kc")]() { return 1; } };
    r.push(log.join(), Object.keys(objDef).join());
    log = [];
    var [d1 = t("d1"), d2 = t("d2")] = [undefined, 0];
    var { e1 = t("e1"), e2 = t("e2") } = { e2: undefined };
    r.push(log.join());
    log = [];
    (function (a = t("pa"), b = t("pb", a)) { log.push("body"); })();
    r.push(log.join());
    log = [];
    `${t("t1")}${t("t2")}`;
    [t("e1"), t("e2")].map(function (x) { return log.push("m" + x); });
    new (function () { log.push("ctor"); return t("newarg"); })(t("arg1"));
    r.push(log.join());
    log = [];
    var cond = t("cond", 0) ? t("yes") : t("no");
    for (var i = t("init", 0); t("test", i < 2); i += t("step", 1))
        log.push("body" + i);
    r.push(log.join());
    log = [];
    var u = undefined;
    try { u[t("prop")] = t("val"); } catch (e) { log.push(e.constructor.name); }
    try { u.x.y = t("val2"); } catch (e) { log.push(e.constructor.name); }
    try { undefinedFn(t("argEvald")); } catch (e) { log.push(e.constructor.name); }
    try { null[t("key")]; } catch (e) { log.push(e.constructor.name); }
    r.push(log.join());
    return r;
}
var hot = 50;
