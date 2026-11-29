function test() {
    var r = [];
    var o = {};
    Object.defineProperty(o, "ro", { value: 1 });
    Object.defineProperty(o, "hidden", { value: 2, writable: true });
    Object.defineProperty(o, "vis", { value: 3, enumerable: true, configurable: true });
    o.ro = 99;
    o.hidden = 5;
    r.push(o.ro, o.hidden, Object.keys(o).join(), JSON.stringify(o), delete o.ro, delete o.vis, Object.getOwnPropertyNames(o).join());
    r.push(JSON.stringify(Object.getOwnPropertyDescriptor(o, "ro")), JSON.stringify(Object.getOwnPropertyDescriptor(o, "hidden")), Object.getOwnPropertyDescriptor(o, "nope"), JSON.stringify(Object.getOwnPropertyDescriptor({ get x() { return 1; } }, "x")) === undefined);
    try { "use strict"; Object.defineProperty(o, "ro", { value: 2 }); } catch (e) { r.push(e.constructor.name); }
    Object.defineProperty(o, "ro2", { value: 1, configurable: true });
    Object.defineProperty(o, "ro2", { value: 2 });
    r.push(o.ro2);
    Object.defineProperty(o, "ro2", { get: function () { return "g"; } });
    r.push(o.ro2, typeof Object.getOwnPropertyDescriptor(o, "ro2").get, Object.getOwnPropertyDescriptor(o, "ro2").configurable);
    try { Object.defineProperty(o, "bad", { get: function () {}, value: 1 }); } catch (e) { r.push(e.constructor.name); }
    try { Object.defineProperty(o, "bad2", { get: 5 }); } catch (e) { r.push(e.constructor.name); }
    try { Object.defineProperty(1, "x", {}); } catch (e) { r.push(e.constructor.name); }
    var calls = [];
    var acc = {
        _v: 1,
        get v() { calls.push("get"); return this._v; },
        set v(x) { calls.push("set" + x); this._v = x * 2; }
    };
    acc.v = 5;
    acc.v += 1;
    r.push(acc.v, calls.join(), Object.keys(acc).join());
    var d = Object.defineProperties({}, { a: { value: 1, enumerable: true }, b: { get: function () { return this.a + 1; }, enumerable: true } });
    r.push(JSON.stringify(d), Object.entries(d).join(";"), Object.getOwnPropertyDescriptors(d).a.writable);
    var arr = [1, 2, 3];
    Object.defineProperty(arr, 1, { value: "x", writable: false });
    arr[1] = "y";
    r.push(arr.join(), Object.isFrozen(arr));
    Object.defineProperty(arr, "length", { value: 1 });
    r.push(arr.length, arr.join());
    var proto = { set p(v) { this._p = "proto" + v; } };
    var inst = Object.create(proto);
    inst.p = 1;
    r.push(inst._p, Object.keys(inst).join(), inst.hasOwnProperty("p"));
    var roProto = Object.create(Object.defineProperty({}, "q", { value: 1 }));
    roProto.q = 2;
    r.push(roProto.q, roProto.hasOwnProperty("q"));
    return r;
}
var hot = 60;
