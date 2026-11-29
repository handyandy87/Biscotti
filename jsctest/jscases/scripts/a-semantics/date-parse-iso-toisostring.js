function test() {
    var r = [];
    var iso = ["2020-01-01T00:00:00Z", "2020-01-01T00:00:00.000Z", "2020-02-29T12:30:45.678Z", "2021-02-29T00:00:00Z", "1970-01-01T00:00:00Z", "1969-12-31T23:59:59.999Z", "2000-12-31T23:59:59Z", "2038-01-19T03:14:08Z", "9999-12-31T23:59:59.999Z", "+010000-01-01T00:00:00Z", "-000001-01-01T00:00:00Z", "+275760-09-13T00:00:00.000Z", "+275760-09-13T00:00:00.001Z", "2020-01-01T00:00:00+01:00", "2020-01-01T00:00:00-05:30", "2020-01-01T24:00:00Z", "2020-01-01T24:00:01Z", "2020-13-01T00:00:00Z", "2020-00-10T00:00:00Z", "2020-01-32T00:00:00Z", "2020-01-01T25:00:00Z", "2020-01-01T00:60:00Z", "2020-01-01T00:00:60Z", "2020-01-01Z", "2020-01-01", "2020-01", "2020", "2020-01-01T00:00:00.1Z", "2020-01-01T00:00:00.123456Z", "2020-01-01T00:00Z", "20200101", "-000000-01-01T00:00:00Z", "abc", "", "2020-01-01T00:00:00z", "2020-01-01t00:00:00Z", "2020-06-15T10:00:00Z", "1900-01-01T00:00:00Z", "1600-02-29T00:00:00Z", "1900-02-29T00:00:00Z"];
    var out = [];
    for (var i = 0; i < iso.length; i++) {
        var s = iso[i];
        var hasZ = /Z$|[+-]\d\d:\d\d$/.test(s) && /T/.test(s) || /^[+-]?\d{4,6}(-\d\d(-\d\d)?)?$/.test(s) || /^\d{4}-\d\d-\d\dZ$/.test(s);
        var v = Date.parse(s);
        out.push(hasZ || v !== v ? (v !== v ? "NaN" : v) : "local");
    }
    r.push(out.join());
    var rt = [];
    var times = [0, -1, 1, 951782400000, 1e12, -1e12, 4102444800000, 2147483647000, 2147483648000, 4294967296000, -2147483648000, 253402300799999, 1583020800000, -62135596800000, -62198755200000, 8.64e15, -8.64e15, 1234567890123, 123456789012345];
    for (var i = 0; i < times.length; i++) {
        var s = new Date(times[i]).toISOString();
        rt.push(s + (Date.parse(s) === times[i] ? "" : "!"));
    }
    r.push(rt.join(" "));
    r.push(new Date("2020-03-01T00:00:00Z").getTime(), new Date("2020-03-01T00:00:00Z").toISOString(), new Date("2020-03-01T00:00:00.5Z").getUTCMilliseconds(), Date.parse("2020-03-01T05:00:00+05:00") === Date.parse("2020-03-01T00:00:00Z"), Date.parse("2020-03-01T00:00:00-08:00") - Date.parse("2020-03-01T00:00:00Z"), new Date("2020-03-01T00:00:00Z").toJSON(), new Date(Date.parse("2020-03-01T00:00:00Z")).getTime());
    var local = new Date(2020, 5, 15, 12, 0, 0);
    var offset = local.getTimezoneOffset();
    var utcFromLocal = Date.UTC(2020, 5, 15, 12, 0, 0) + offset * 60000;
    r.push(local.getTime() === utcFromLocal, local.getFullYear(), local.getMonth(), local.getDate(), local.getHours());
    var localNoZ = Date.parse("2020-06-15T12:00:00");
    r.push(localNoZ === local.getTime(), Date.parse("2020-06-15") === Date.UTC(2020, 5, 15), Date.parse("2020-06-15T00:00:00") === new Date(2020, 5, 15).getTime());
    var edge = new Date(2020, 0, 1);
    r.push(edge.getTime() - Date.UTC(2020, 0, 1) === edge.getTimezoneOffset() * 60000, new Date(1970, 0, 1).getTime() === new Date(1970, 0, 1, 0).getTime(), typeof new Date(2020, 5, 15).getTimezoneOffset());
    r.push(new Date(2020, 0, 1).getDay() === new Date(Date.UTC(2020, 0, 1) + new Date(2020, 0, 1).getTimezoneOffset() * 60000).getUTCDay(), new Date(2020, 0, 31, 12).getDate(), new Date(2020, 1, 30, 12).getMonth(), new Date(1969, 11, 31, 12).getFullYear(), new Date(2038, 5, 1, 12).getFullYear(), new Date(99, 0, 1, 12).getFullYear(), new Date(100, 0, 1, 12).getFullYear());
    var tr = [];
    ["2020-05-17T10:20:30.400Z", "1999-12-31T23:59:59.999Z"].forEach(function (s) { var d = new Date(s); tr.push(d.toISOString() === s, d.toJSON() === s, JSON.parse(JSON.stringify(d)) === s); });
    r.push(tr.join());
    r.push(new Date(2020, 0, 1) instanceof Date, new Date("2020-01-01T00:00:00Z") - new Date("2019-12-31T00:00:00Z"), new Date(new Date(5)).getTime(), new Date("5").getTime() !== new Date("5").getTime() || 1, new Date(true).getTime(), new Date(null).getTime(), new Date(undefined).getTime(), new Date("x").getTime(), new Date(2020, 0, 1, 0, 0, 0, 0.9).getMilliseconds() >= 0);
    return r;
}
var hot = 30;
