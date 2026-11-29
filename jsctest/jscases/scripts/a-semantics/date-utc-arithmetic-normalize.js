function test() {
    var r = [];
    r.push(Date.UTC(1970, 0, 1), Date.UTC(2000, 0, 1), Date.UTC(2000, 1, 29), Date.UTC(1999, 1, 29), Date.UTC(2024, 11, 31, 23, 59, 59, 999), Date.UTC(1969, 11, 31, 23, 59, 59, 999), Date.UTC(1900, 0, 1), Date.UTC(1, 0, 1), Date.UTC(99, 0, 1), Date.UTC(100, 0, 1), Date.UTC(2038, 0, 19, 3, 14, 8), Date.UTC(2038, 0, 19, 3, 14, 7), Date.UTC(2100, 1, 29), Date.UTC(2100, 2, 1), Date.UTC(275760, 8, 13), Date.UTC(275760, 8, 14), Date.UTC(-271821, 3, 20), Date.UTC(-271821, 3, 19), Date.UTC(), Date.UTC(2020), Date.UTC(2020, 5));
    r.push(new Date(Date.UTC(2020, 12, 1)).toISOString(), new Date(Date.UTC(2020, -1, 1)).toISOString(), new Date(Date.UTC(2020, 0, 0)).toISOString(), new Date(Date.UTC(2020, 0, 32)).toISOString(), new Date(Date.UTC(2020, 1, 30)).toISOString(), new Date(Date.UTC(2021, 1, 29)).toISOString(), new Date(Date.UTC(2020, 0, 1, 24)).toISOString(), new Date(Date.UTC(2020, 0, 1, 0, 60)).toISOString(), new Date(Date.UTC(2020, 0, 1, 0, 0, -1)).toISOString(), new Date(Date.UTC(2020, 0, 1, 0, 0, 0, 1500)).toISOString(), new Date(Date.UTC(2020, 14, 40)).toISOString(), new Date(Date.UTC(2020, 0, -365)).toISOString(), new Date(Date.UTC(2020, 24, 1)).toISOString(), new Date(Date.UTC(2020.9, 0.9, 1.9)).toISOString());
    var leap = [];
    for (var y = 1896; y <= 2104; y += 4)
        if (new Date(Date.UTC(y, 1, 29)).getUTCMonth() !== 1)
            leap.push(y);
    r.push(leap.join());
    var days = 0;
    for (var y = 1900; y < 2100; y++)
        days += (Date.UTC(y + 1, 0, 1) - Date.UTC(y, 0, 1)) / 86400000;
    r.push(days, (Date.UTC(2000, 0, 1) - Date.UTC(1970, 0, 1)) / 86400000, (Date.UTC(2038, 0, 19) - Date.UTC(1970, 0, 1)) / 86400000);
    var d = new Date(Date.UTC(2020, 0, 31));
    var res = [];
    for (var m = 0; m < 6; m++) {
        var c = new Date(d.getTime());
        c.setUTCMonth(c.getUTCMonth() + m);
        res.push(c.toISOString().slice(0, 10));
    }
    r.push(res.join());
    var wk = [];
    for (var i = 0; i < 14; i++)
        wk.push(new Date(Date.UTC(1969, 11, 28 + i)).getUTCDay());
    r.push(wk.join(""), new Date(Date.UTC(1600, 0, 1)).getUTCDay(), new Date(Date.UTC(2100, 0, 1)).getUTCDay(), new Date(Date.UTC(-1, 0, 1)).getUTCDay());
    var years = [-100, -1, 0, 1, 99, 100, 1000, 1969, 2038, 2039, 9999, 10000, 100000];
    r.push(years.map(function (y) { var d = new Date(Date.UTC(2000, 0, 1)); d.setUTCFullYear(y); return d.toISOString(); }).join());
    r.push(new Date(0).getUTCFullYear(), new Date(-1).getUTCFullYear(), new Date(8.64e15).toISOString(), new Date(-8.64e15).toISOString(), new Date(8.64e15 + 1).getTime(), new Date(NaN).getTime(), new Date(0).valueOf(), +new Date(1e12), new Date(2020, 0).getTime() === new Date(2020, 0, 1, 0, 0, 0, 0).getTime());
    return r;
}
var hot = 40;
