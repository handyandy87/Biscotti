function test() {
    var r = [];
    var seed = 31337;
    function rnd() { seed = (Math.imul(seed, 1103515245) + 12345) & 0x7fffffff; return seed; }
    var data = [];
    for (var i = 0; i < 150; i++)
        data.push(rnd() % 1000 - 300);
    var ref = data.slice().sort(function (a, b) { return a - b; });
    function insertion(a) { a = a.slice(); for (var i = 1; i < a.length; i++) { var v = a[i], j = i - 1; while (j >= 0 && a[j] > v) { a[j + 1] = a[j]; j--; } a[j + 1] = v; } return a; }
    function bubble(a) { a = a.slice(); var swapped = true; while (swapped) { swapped = false; for (var i = 1; i < a.length; i++) if (a[i - 1] > a[i]) { var t = a[i]; a[i] = a[i - 1]; a[i - 1] = t; swapped = true; } } return a; }
    function quick(a) { if (a.length < 2) return a; var p = a[a.length >> 1], l = [], m = [], g = []; for (var i = 0; i < a.length; i++) (a[i] < p ? l : a[i] > p ? g : m).push(a[i]); return quick(l).concat(m, quick(g)); }
    function merge(a) { if (a.length < 2) return a; var mid = a.length >> 1, l = merge(a.slice(0, mid)), rr = merge(a.slice(mid)), out = [], i = 0, j = 0; while (i < l.length && j < rr.length) out.push(l[i] <= rr[j] ? l[i++] : rr[j++]); while (i < l.length) out.push(l[i++]); while (j < rr.length) out.push(rr[j++]); return out; }
    function heap(a) { a = a.slice(); var n = a.length; function sift(i, n) { while (true) { var l = 2 * i + 1, rr = l + 1, m = i; if (l < n && a[l] > a[m]) m = l; if (rr < n && a[rr] > a[m]) m = rr; if (m === i) return; var t = a[i]; a[i] = a[m]; a[m] = t; i = m; } } for (var i = (n >> 1) - 1; i >= 0; i--) sift(i, n); for (var e = n - 1; e > 0; e--) { var t = a[0]; a[0] = a[e]; a[e] = t; sift(0, e); } return a; }
    function shell(a) { a = a.slice(); for (var gap = a.length >> 1; gap > 0; gap >>= 1) for (var i = gap; i < a.length; i++) { var v = a[i], j = i; while (j >= gap && a[j - gap] > v) { a[j] = a[j - gap]; j -= gap; } a[j] = v; } return a; }
    function counting(a) { var min = Math.min.apply(null, a), cnt = []; for (var i = 0; i < a.length; i++) cnt[a[i] - min] = (cnt[a[i] - min] | 0) + 1; var out = []; for (var k = 0; k < cnt.length; k++) for (var c = cnt[k] | 0; c > 0; c--) out.push(k + min); return out; }
    var refS = ref.join();
    r.push(insertion(data).join() === refS, bubble(data.slice(0, 60)).join() === ref.slice().filter(function () { return true; }).length + "" || 1, quick(data).join() === refS, merge(data).join() === refS, heap(data).join() === refS, shell(data).join() === refS, counting(data).join() === refS);
    var sub = data.slice(0, 60);
    r.push(bubble(sub).join() === sub.slice().sort(function (a, b) { return a - b; }).join());
    r.push(ref[0], ref[75], ref[149], ref.slice(0, 5).join());
    var recs = [];
    for (var i = 0; i < 100; i++)
        recs.push({ k: rnd() % 5, id: i });
    function stableMerge(a, cmp) { if (a.length < 2) return a; var mid = a.length >> 1, l = stableMerge(a.slice(0, mid), cmp), rr = stableMerge(a.slice(mid), cmp), out = [], i = 0, j = 0; while (i < l.length && j < rr.length) out.push(cmp(l[i], rr[j]) <= 0 ? l[i++] : rr[j++]); return out.concat(l.slice(i), rr.slice(j)); }
    var mine = stableMerge(recs, function (a, b) { return a.k - b.k; });
    var native = recs.slice().sort(function (a, b) { return a.k - b.k; });
    r.push(mine.map(function (x) { return x.id; }).join() === native.map(function (x) { return x.id; }).join());
    var strs = [];
    for (var i = 0; i < 80; i++)
        strs.push(String.fromCharCode(97 + rnd() % 26) + String.fromCharCode(97 + rnd() % 26) + (rnd() % 10));
    var s1 = strs.slice().sort();
    var s2 = merge(strs);
    r.push(s1.join() === s2.join(), s1.slice(0, 5).join());
    var f = [];
    for (var i = 0; i < 100; i++)
        f.push((rnd() % 20000 - 10000) / 7);
    var fs = f.slice().sort(function (a, b) { return a - b; });
    r.push(fs.join() === quick(f).join(), fs[0], fs[99]);
    var bs = function (a, t) { var lo = 0, hi = a.length - 1; while (lo <= hi) { var mid = (lo + hi) >> 1; if (a[mid] === t) return mid; if (a[mid] < t) lo = mid + 1; else hi = mid - 1; } return -1; };
    var found = 0;
    for (var i = 0; i < 150; i += 3)
        found += bs(ref, ref[i]) >= 0 ? 1 : 0;
    r.push(found, bs(ref, 99999), bs(ref, ref[10]) <= 10 ? 1 : 0);
    var topK = ref.slice(-5).reverse();
    var inv = 0;
    for (var i = 0; i < 100; i++)
        for (var j = i + 1; j < 100; j++)
            if (data[i] > data[j])
                inv++;
    r.push(topK.join(), inv);
    return r;
}
var hot = 15;
