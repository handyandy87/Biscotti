function test() {
    var r = [];
    var order = [];
    JSON.parse('{"x":{"y":[10,20,{"z":1}]},"w":2}', function (k, v) { order.push(k === "" ? "root" : k); return v; });
    r.push(order.join());
    var parsed = JSON.parse('{"a":[1,2,3],"b":{"c":"d"}}', function (k, v) {
        if (typeof v === "number")
            return v * 2;
        if (Array.isArray(v))
            return v.reverse();
        return v;
    });
    r.push(JSON.stringify(parsed));
    var del = JSON.parse('[1,2,3,4]', function (k, v) { return v % 2 ? undefined : v; });
    r.push(del.length, 0 in del, 1 in del, JSON.stringify(del));
    var mutate = JSON.parse('{"a":1,"b":2}', function (k, v) { if (k === "a") { this.b = 99; this.c = 3; } return v; });
    r.push(JSON.stringify(mutate));
    var visited = [];
    JSON.parse('{"a":1,"b":2}', function (k, v) { visited.push(k); if (k === "a") delete this.b; return v; });
    r.push(visited.join());
    var dates = JSON.parse('{"d":"2020-01-01T00:00:00.000Z","n":"x"}', function (k, v) { return typeof v === "string" && /^\d{4}-\d\d-\d\dT/.test(v) ? new Date(v) : v; });
    r.push(dates.d instanceof Date, dates.d.getTime(), dates.n);
    var obj = { s: "str", n: 12.5, b: true, nl: null, a: [1, [2, [3, [4]]]], o: { p: { q: {} } }, u: "\u00e9\ud83d\ude00", e: "", z: -0 };
    var text = JSON.stringify(obj);
    var rt = JSON.parse(text);
    r.push(text, JSON.stringify(rt) === text, Object.is(rt.z, 0), Object.is(JSON.parse("-0"), -0));
    var nums = [0, 1, -1, 0.5, 1e21, 1e-7, 123456789012, 2 ** 53, 2 ** 53 + 2, 5e-324, 1.7976931348623157e308, 0.1, 1 / 3, 100, 1e5, 1e300, 4.35, 1.005];
    var allSame = nums.every(function (n) { return JSON.parse(JSON.stringify(n)) === n; });
    r.push(allSame, JSON.stringify(nums));
    var seed = 12345;
    var items = [];
    for (var i = 0; i < 100; i++) {
        seed = (Math.imul(seed, 1103515245) + 12345) | 0;
        items.push({ k: seed, f: seed / 997, s: String(seed >>> 3), b: !!(seed & 1), arr: [seed & 7, (seed >> 3) & 7] });
    }
    var t1 = JSON.stringify(items);
    var t2 = JSON.stringify(JSON.parse(t1));
    r.push(t1.length, t1 === t2, JSON.parse(t1)[42].f === items[42].f, t1.slice(0, 80));
    var wide = {};
    for (var i = 0; i < 300; i++)
        wide["key" + i] = i;
    var wt = JSON.stringify(wide);
    r.push(wt.length, Object.keys(JSON.parse(wt)).length, JSON.parse(wt).key299);
    var nest = "";
    for (var i = 0; i < 300; i++)
        nest += "[";
    for (var i = 0; i < 300; i++)
        nest += "]";
    var d = 0, cur = JSON.parse(nest);
    while (Array.isArray(cur) && cur.length) {
        cur = cur[0];
        d++;
    }
    r.push(d, nest.length);
    var s = '{"a":"' + "x".repeat(5000) + '"}';
    r.push(JSON.parse(s).a.length, JSON.stringify(JSON.parse(s)).length);
    return r;
}
var hot = 30;
