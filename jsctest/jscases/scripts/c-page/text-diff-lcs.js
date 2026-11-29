var hot = 30;

function rng(seed) {
    var s = seed >>> 0;
    return function () {
        s = (s + 0x6D2B79F5) >>> 0;
        var t = s;
        t = Math.imul(t ^ (t >>> 15), t | 1);
        t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
        return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
    };
}

function lcsDiff(a, b) {
    var n = a.length, m = b.length;
    var t = [];
    for (var i = 0; i <= n; i++) {
        t.push(new Array(m + 1).fill(0));
    }
    for (i = n - 1; i >= 0; i--)
        for (var j = m - 1; j >= 0; j--)
            t[i][j] = a[i] === b[j] ? t[i + 1][j + 1] + 1 : Math.max(t[i + 1][j], t[i][j + 1]);
    var ops = [];
    i = 0;
    var jj = 0;
    while (i < n && jj < m) {
        if (a[i] === b[jj]) {
            ops.push(" " + a[i]);
            i++;
            jj++;
        } else if (t[i + 1][jj] >= t[i][jj + 1])
            ops.push("-" + a[i++]);
        else
            ops.push("+" + b[jj++]);
    }
    while (i < n)
        ops.push("-" + a[i++]);
    while (jj < m)
        ops.push("+" + b[jj++]);
    return ops;
}

function myers(a, b) {
    var n = a.length, m = b.length, max = n + m;
    var v = { 1: 0 };
    var trace = [];
    for (var d = 0; d <= max; d++) {
        trace.push(Object.assign({}, v));
        for (var k = -d; k <= d; k += 2) {
            var x;
            if (k === -d || (k !== d && v[k - 1] < v[k + 1]))
                x = v[k + 1];
            else
                x = v[k - 1] + 1;
            var y = x - k;
            while (x < n && y < m && a[x] === b[y]) {
                x++;
                y++;
            }
            v[k] = x;
            if (x >= n && y >= m)
                return backtrack(a, b, trace, d);
        }
    }
    return [];
}

function backtrack(a, b, trace, dEnd) {
    var x = a.length, y = b.length;
    var ops = [];
    for (var d = dEnd; d > 0; d--) {
        var v = trace[d];
        var k = x - y;
        var prevK = k === -d || (k !== d && v[k - 1] < v[k + 1]) ? k + 1 : k - 1;
        var prevX = v[prevK], prevY = prevX - prevK;
        while (x > prevX && y > prevY) {
            ops.push(" " + a[x - 1]);
            x--;
            y--;
        }
        if (x === prevX)
            ops.push("+" + b[y - 1]);
        else
            ops.push("-" + a[x - 1]);
        x = prevX;
        y = prevY;
    }
    while (x > 0 && y > 0) {
        ops.push(" " + a[x - 1]);
        x--;
        y--;
    }
    return ops.reverse();
}

function apply(a, ops) {
    var out = [];
    var i = 0;
    ops.forEach(function (o) {
        if (o[0] === " ") { out.push(a[i]); i++; }
        else if (o[0] === "-") i++;
        else out.push(o.slice(1));
    });
    return out;
}

function test() {
    var rand = rng(555);
    var lines = [];
    for (var i = 0; i < 60; i++)
        lines.push("line" + Math.floor(rand() * 40));
    var edited = lines.slice();
    for (i = 0; i < 12; i++) {
        var p = Math.floor(rand() * edited.length);
        var q = rand();
        if (q < 0.4)
            edited.splice(p, 1);
        else if (q < 0.8)
            edited.splice(p, 0, "new" + i);
        else
            edited[p] = "chg" + i;
    }
    var d1 = lcsDiff(lines, edited);
    var d2 = myers(lines, edited);
    var counts = function (ops) {
        var c = { " ": 0, "+": 0, "-": 0 };
        ops.forEach(function (o) { c[o[0]]++; });
        return c[" "] + "/" + c["+"] + "/" + c["-"];
    };
    var small = myers("ABCABBA".split(""), "CBABAC".split(""));
    var h = 0;
    d2.forEach(function (o) {
        for (var k = 0; k < o.length; k++)
            h = Math.imul(h ^ o.charCodeAt(k), 16777619);
    });
    return [counts(d1), counts(d2), apply(lines, d1).join() === edited.join(), apply(lines, d2).join() === edited.join(),
        small.join(""), myers([], ["a"]).join(""), myers(["a"], []).join(""), myers(["x"], ["x"]).join(""), h >>> 0];
}
