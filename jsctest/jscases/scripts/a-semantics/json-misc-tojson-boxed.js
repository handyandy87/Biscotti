function test() {
    var r = [];
    var proto = { toJSON: function () { return "proto-json"; } };
    var child = Object.create(proto);
    child.a = 1;
    r.push(JSON.stringify(child), JSON.stringify({ c: child }), JSON.stringify([child]));
    class Point {
        constructor(x, y) { this.x = x; this.y = y; }
        toJSON() { return [this.x, this.y]; }
    }
    r.push(JSON.stringify(new Point(1, 2)), JSON.stringify({ p: new Point(3, 4), list: [new Point(5, 6)] }), JSON.stringify(new Point(1, 2), null, 1));
    class Hidden { constructor() { this.shown = 1; Object.defineProperty(this, "hidden", { value: 2, enumerable: false }); } get computed() { return 3; } }
    r.push(JSON.stringify(new Hidden()), JSON.stringify(Object.assign(new Hidden(), { extra: 4 })));
    var getterObj = { get g() { return "from-getter"; }, set s(v) {} };
    r.push(JSON.stringify(getterObj));
    var order = [];
    var trace = { get a() { order.push("a"); return 1; }, get b() { order.push("b"); return { toJSON: function () { order.push("b.toJSON"); return 2; } }; }, c: { toJSON: function () { order.push("c.toJSON"); return 3; } } };
    JSON.stringify(trace, function (k, v) { order.push("rep:" + k); return v; });
    r.push(order.join());
    r.push(JSON.stringify({ a: new Boolean(true), b: new Number(1.5), c: new String("s"), d: Object(Symbol.iterator), e: [new Boolean(false)] }));
    var numObj = new Number(5);
    numObj.valueOf = function () { return 99; };
    var strObj = new String("abc");
    strObj.toString = function () { return "overridden"; };
    r.push(JSON.stringify([numObj, strObj]));
    var arr = [1, 2, 3];
    arr.extra = "no";
    arr[10] = 4;
    r.push(JSON.stringify(arr), JSON.stringify(Object.assign([1], { length2: 1 })));
    var ta = new Float64Array([1.5, NaN, -0]);
    r.push(JSON.stringify(ta), JSON.stringify(Array.from(ta)), JSON.stringify(new Uint8Array(0)));
    var frozen = Object.freeze({ a: [1, 2], b: { c: 3 } });
    r.push(JSON.stringify(frozen), JSON.stringify(Object.preventExtensions({ x: 1 })));
    r.push(JSON.stringify({ k: "v" }, null, "\t"), JSON.stringify([1, [2, { a: 3 }]], null, "\t").split("\n").length, JSON.stringify({ a: [] , b: {} }, null, 4));
    var circ = { x: {} };
    circ.x.y = circ.x;
    var ok = true;
    try { JSON.stringify(circ); ok = false; } catch (e) { ok = e instanceof TypeError; }
    r.push(ok);
    r.push(JSON.stringify("\u2028\u2029") === '"\u2028\u2029"', JSON.stringify({ "": 1 }), JSON.stringify({ " ": 2, "a b": 3 }), JSON.stringify([[], {}, [[]], [{}], {}]), JSON.stringify({ a: [[[]]] }), JSON.parse(JSON.stringify({ a: [1, { b: [2, 3] }] })).a[1].b[1]);
    return r;
}
var hot = 40;
