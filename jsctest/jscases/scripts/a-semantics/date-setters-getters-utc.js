function test() {
    var r = [];
    var d = new Date(Date.UTC(2020, 1, 29, 12, 30, 45, 678));
    r.push(d.getUTCFullYear(), d.getUTCMonth(), d.getUTCDate(), d.getUTCDay(), d.getUTCHours(), d.getUTCMinutes(), d.getUTCSeconds(), d.getUTCMilliseconds(), d.getTime());
    var ops = [
        function (x) { return x.setUTCFullYear(2021); },
        function (x) { return x.setUTCFullYear(2021, 0, 31); },
        function (x) { return x.setUTCMonth(12); },
        function (x) { return x.setUTCMonth(-1, 15); },
        function (x) { return x.setUTCDate(0); },
        function (x) { return x.setUTCDate(32); },
        function (x) { return x.setUTCHours(25); },
        function (x) { return x.setUTCHours(-1, 61, 61, 1001); },
        function (x) { return x.setUTCMinutes(90); },
        function (x) { return x.setUTCSeconds(-1); },
        function (x) { return x.setUTCMilliseconds(-1); },
        function (x) { return x.setUTCMilliseconds(1e9); },
        function (x) { return x.setTime(0); },
        function (x) { return x.setTime(8.64e15 + 1); },
        function (x) { return x.setUTCFullYear(NaN); },
        function (x) { return x.setUTCDate(); },
        function (x) { return x.setUTCMonth("2"); },
        function (x) { return x.setUTCHours(1.9, 2.9); },
    ];
    for (var i = 0; i < ops.length; i++) {
        var c = new Date(d.getTime());
        var ret = ops[i](c);
        r.push(ret + "|" + (isNaN(c.getTime()) ? "invalid" : c.toISOString()));
    }
    var inv = new Date(NaN);
    r.push(inv.setUTCFullYear(2020), inv.toISOString === undefined, new Date(NaN).setUTCMonth(1), isNaN(inv.getUTCDay()), String(new Date(NaN)), new Date(NaN).toJSON(), JSON.stringify({ d: new Date(NaN) }), JSON.stringify({ d: new Date(0) }));
    try { new Date(NaN).toISOString(); } catch (e) { r.push(e.constructor.name); }
    var neg = new Date(Date.UTC(1969, 11, 31, 23, 59, 59, 999));
    r.push(neg.getTime(), neg.getUTCMilliseconds(), neg.getUTCSeconds(), neg.getUTCDay(), new Date(-1).toISOString(), new Date(-86400000 * 365.25 * 100).toISOString(), new Date(-62198755200000).toISOString(), new Date(-62167219200000).toISOString(), new Date(-62167219200001).toISOString(), new Date(253402300800000).toISOString(), new Date(-62198755200001).toISOString());
    var cmp = [new Date(5), new Date(1), new Date(3)].sort(function (a, b) { return a - b; }).map(Number).join();
    r.push(cmp, new Date(5) < new Date(6), new Date(5) == new Date(5), +new Date(5) === +new Date(5), new Date(5) - new Date(2), new Date(5) + 1 === new Date(5).toString() + "1", typeof (new Date(0) + 0), typeof (new Date(0) - 0), Date.length, Date.prototype.constructor === Date, Object.prototype.toString.call(new Date(0)), typeof Date(0), Date(0) === new Date(0).toString().length ? 1 : 0 | 0);
    var acc = 0;
    for (var i = 0; i < 200; i++) {
        var x = new Date(Date.UTC(1990 + i % 40, i % 12, 1 + i % 28, i % 24, i % 60, i % 60));
        acc += x.getUTCDay() * 7 + x.getUTCDate() + x.getUTCMonth() + x.getUTCHours();
        x.setUTCDate(x.getUTCDate() + i);
        acc += x.getUTCMonth();
    }
    r.push(acc);
    return r;
}
var hot = 40;
