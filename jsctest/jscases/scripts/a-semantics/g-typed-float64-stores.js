var hot = 50;

var values = [-489179851.9241439, 179948932.91006064, -473334531.86411846, 712005540.3766277, 860982581.651248, -140796.5800999403, 0.1, -0, NaN, Infinity, 1e40, 1.401298464324817e-45, 3.4028235677973366e38];

function test() {
    var a = new Float64Array(values.length);
    for (var i = 0; i < values.length; i++)
        a[i] = values[i];
    var r = [];
    for (var j = 0; j < a.length; j++)
        r.push(a[j]);
    return r;
}
