function test() {
    var r = [];
    var log = [];
    function side(v) { log.push(v); return v; }
    var o = { a: { b: { c: 1 } }, arr: [10, 20], f() { return this.a; }, n: null, z: 0, e: "", u: undefined, g() { return undefined; } };
    r.push(o?.a?.b?.c, o.x?.y.z.w, o.n?.x, o?.["a"]?.["b"]?.c, o.arr?.[1], o.nope?.[side("never")], o.f?.().b.c, o.nof?.(), o.g?.()?.x, o?.f?.()?.b?.c, o.a.b.nope?.c);
    r.push(log.join(), (null)?.x, (undefined)?.[0], null?.x.y.z, typeof o?.a, delete o?.a?.b?.c, o.a.b.c, delete o.nope?.x, delete null?.x);
    var calls = [];
    var obj = { m() { calls.push(this === obj); return 1; } };
    obj?.m();
    obj.m?.();
    (obj?.m)();
    (obj.m)?.();
    r.push(calls.join());
    r.push(o.z ?? "d", o.e ?? "d", o.n ?? "d", o.u ?? "d", o.missing ?? "d", false ?? "d", NaN ?? "d", 0 ?? side("not-called"), null ?? undefined ?? "chain", (null || undefined) ?? "paren", (null ?? 0) || "or");
    var x = null, y = 0, z = "s", w;
    x ??= "x1";
    y ||= "y1";
    z &&= "z1";
    w ??= side("w-called");
    x ??= side("x-not-called");
    z ||= side("z-not-called");
    r.push(x, y, z, w);
    var obj2 = { a: null, b: 0, c: 1, get d() { log.push("get-d"); return 5; }, set d(v) { log.push("set-d" + v); } };
    log = [];
    obj2.a ??= 5;
    obj2.b ||= 6;
    obj2.c &&= 7;
    obj2.d ||= 8;
    obj2.d &&= 9;
    obj2.d ??= 10;
    r.push(JSON.stringify(obj2), log.join());
    var arr = [null, 0, 1];
    var idx = 0;
    arr[idx++] ??= "a";
    arr[idx++] ||= "b";
    arr[idx++] &&= "c";
    r.push(arr.join(), idx);
    var cnt = 0;
    var holder = { get v() { cnt++; return 1; }, set v(x) { cnt += 100; } };
    holder.v ||= 2;
    holder.v &&= 3;
    holder.v ??= 4;
    r.push(cnt);
    const k = 1;
    try { k ||= 2; r.push("const-short-ok"); k &&= 3; } catch (e) { r.push(e.constructor.name); }
    var chain = { l1: { l2: { l3: { l4: "deep" } } } };
    r.push(chain?.l1?.l2?.l3?.l4, chain?.["l1"]?.["l2"]?.l3?.["l4"]?.length, chain.l1?.l2?.nope?.l3?.l4, (chain?.l1).l2 === chain.l1.l2);
    var fnOrNull = null;
    r.push(fnOrNull?.(side("no")), (function () { return 7; })?.(), "str"?.length, 5?.toFixed(1), [1, 2]?.map(function (v) { return v * 2; }));
    r.push(1 + (o?.arr?.length ?? 0), o?.arr?.length > 1 ? "long" : "short", o?.n?.length ?? "none");
    try { o.nope.x; } catch (e) { r.push(e.constructor.name); }
    try { null?.x.y; r.push("short-ok"); (o.a?.zzz).y; } catch (e) { r.push(e.constructor.name); }
    return r;
}
var hot = 60;
