function test() {
    var r = [];
    function mul(a, b, n) { var c = []; for (var i = 0; i < n; i++) { c[i] = []; for (var j = 0; j < n; j++) { var s = 0; for (var k = 0; k < n; k++) s += a[i][k] * b[k][j]; c[i][j] = s; } } return c; }
    var n = 6, a = [], b = [];
    for (var i = 0; i < n; i++) { a[i] = []; b[i] = []; for (var j = 0; j < n; j++) { a[i][j] = (i + 1) * 0.5 + j; b[i][j] = (i - j) / 4; } }
    var c = mul(a, b, n);
    r.push(c[0].join(), c[5].join(), c[2][3]);
    var tr = 0;
    for (var i = 0; i < n; i++)
        tr += c[i][i];
    r.push(tr);
    function det(m) { var n = m.length; if (n === 1) return m[0][0]; var d = 0; for (var j = 0; j < n; j++) { var sub = []; for (var i = 1; i < n; i++) sub.push(m[i].filter(function (_, k) { return k !== j; })); d += (j % 2 ? -1 : 1) * m[0][j] * det(sub); } return d; }
    r.push(det([[2, 0, 1], [1, 3, 2], [1, 1, 1]]), det([[1, 2, 3, 4], [5, 6, 7, 8], [2, 6, 4, 8], [3, 1, 1, 2]]), det([[0.5, 1.5], [2.25, 3]]));
    function solve(A, bv) { var n = bv.length, M = A.map(function (row, i) { return row.concat(bv[i]); }); for (var i = 0; i < n; i++) { var p = i; for (var k = i + 1; k < n; k++) if (Math.abs(M[k][i]) > Math.abs(M[p][i])) p = k; var t = M[i]; M[i] = M[p]; M[p] = t; for (var k = i + 1; k < n; k++) { var f = M[k][i] / M[i][i]; for (var j = i; j <= n; j++) M[k][j] -= f * M[i][j]; } } var x = []; for (var i = n - 1; i >= 0; i--) { var s = M[i][n]; for (var j = i + 1; j < n; j++) s -= M[i][j] * x[j]; x[i] = s / M[i][i]; } return x; }
    r.push(solve([[2, 1, -1], [-3, -1, 2], [-2, 1, 2]], [8, -11, -3]).map(function (v) { return v.toFixed(9); }).join());
    var v = [3, 4, 12];
    var len = Math.sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    r.push(len, v.map(function (x) { return x / len; }).join());
    var cross = [v[1] * 2 - v[2] * 1, v[2] * 3 - v[0] * 2, v[0] * 1 - v[1] * 3];
    r.push(cross.join());
    var x = 1, y = 0, ang = 0;
    for (var i = 0; i < 100; i++) { var nx = x * 0.9995 - y * 0.03, ny = x * 0.03 + y * 0.9995; x = nx; y = ny; }
    r.push(x.toPrecision(10), y.toPrecision(10));
    var s = 0;
    for (var i = 1; i <= 200; i++)
        s += 1 / (i * i);
    r.push(s, Math.sqrt(s * 6).toPrecision(10));
    var p = 1;
    for (var i = 1; i <= 25; i++)
        p *= i;
    r.push(p, p / 1e20, Math.floor(p / 7) % 1000);
    var newton = 2;
    for (var i = 0; i < 8; i++)
        newton = (newton + 7 / newton) / 2;
    r.push(newton, newton * newton);
    var poly = [1, -3, 0.5, 2], px = 1.5, hv = 0;
    for (var i = 0; i < poly.length; i++)
        hv = hv * px + poly[i];
    r.push(hv);
    return r;
}
var hot = 50;
