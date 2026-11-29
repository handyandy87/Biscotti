function test() {
    var r = [];
    var z = 0, nz = -0, neg = -5, pos = 5;
    r.push(Object.is(z * neg, -0), Object.is(nz * pos, -0), Object.is(nz * nz, 0), Object.is(neg * z, -0));
    r.push(1 / (z / neg), 1 / (nz / neg), 1 / (nz + nz), 1 / (nz + z), 1 / (nz - z), 1 / (z - z), 1 / (nz - nz));
    r.push(Math.round(-0.4), Math.round(-0.5), Math.round(0.4), Math.round(-0), Math.round(-0.51), Math.round(2.5), Math.round(-2.5));
    r.push(Object.is(Math.ceil(-0.5), -0), Object.is(Math.floor(-0), -0), Object.is(Math.trunc(-0.9), -0), Object.is(Math.abs(-0), 0));
    r.push(Object.is(parseFloat("-0"), -0), Object.is(Number("-0"), -0), Object.is(+"-0", -0), Object.is(-"0", -0), Object.is(parseInt("-0"), -0));
    r.push(Object.is(JSON.parse("-0"), -0), String(-0), (-0).toString(), `${-0}`, JSON.stringify(-0), (-0).toFixed(2));
    r.push(-0 === 0, Object.is(-0, 0), [-0].includes(0), [-0].indexOf(0), [0].indexOf(-0), new Set([-0, 0]).size);
    r.push(Object.is(Math.max(-0, 0), 0), Object.is(Math.min(0, -0), -0), Object.is(Math.max(), -Infinity), Object.is(Math.sign(-0), -0));
    r.push(Object.is(-0 | 0, 0), Object.is(-0 >> 0, 0), Object.is(Math.fround(-0), -0), Object.is(Math.sqrt(-0), -0));
    r.push(Object.is(-1 % 1, -0), Object.is(-4 % 2, -0), Object.is(4 % -2, 0), Object.is(0 * -1, -0));
    var a = [0, -0, 1];
    r.push(a.map(function (x) { return 1 / x; }), Object.is(a[1] * a[2], -0));
    var m = 3;
    m *= -0;
    var d = -0;
    d += 0;
    var e = -0;
    e -= 0;
    r.push(Object.is(m, -0), Object.is(d, 0), Object.is(e, -0));
    r.push(Object.is(Math.atan2(-0, 1), -0), Object.is(Math.atan2(0, -0), Math.PI), Object.is(Math.pow(-0, 3), -0), Object.is(Math.pow(-0, 2), 0), (-0) ** -1);
    return r;
}
var hot = 100;
