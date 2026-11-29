var hot = 20;

var CATS = ["music", "gaming", "irl", "art", "sports", "talk", "tech", "food"];
var DATA = (function () {
    var x = 31337;
    var items = [];
    for (var i = 0; i < 10000; i++) {
        x ^= x << 13;
        x ^= x >>> 17;
        x ^= x << 5;
        var u = x >>> 0;
        var y = (u & 0xfff) * ((u >>> 12) & 0xff) >>> 4;
        items.push({
            id: i,
            cat: CATS[u & 7],
            viewers: y % 5000,
            score: ((u >>> 20) % 20) * 5,
            lang: (u >>> 28) < 10 ? "en" : (u >>> 28) < 13 ? "es" : "de"
        });
    }
    return items;
})();

function groupBy(items, keyFn) {
    var acc = {};
    for (var i = 0; i < items.length; i++) {
        var k = keyFn(items[i]);
        var g = acc[k];
        if (g)
            g.push(items[i]);
        else
            acc[k] = [items[i]];
    }
    return acc;
}

function mergeSort(arr, cmp) {
    if (arr.length < 2)
        return arr;
    var mid = arr.length >> 1;
    var l = mergeSort(arr.slice(0, mid), cmp), r = mergeSort(arr.slice(mid), cmp);
    var out = [];
    var i = 0, j = 0;
    while (i < l.length && j < r.length)
        out.push(cmp(r[j], l[i]) < 0 ? r[j++] : l[i++]);
    while (i < l.length)
        out.push(l[i++]);
    while (j < r.length)
        out.push(r[j++]);
    return out;
}

function test() {
    var groups = groupBy(DATA, function (x) { return x.cat + "/" + x.lang; });
    var names = Object.keys(groups).sort();
    var stats = names.map(function (n) {
        var g = groups[n];
        var total = 0, best = g[0];
        for (var q = 0; q < g.length; q++) {
            total += g[q].viewers;
            if (g[q].viewers > best.viewers)
                best = g[q];
        }
        return n + ":" + g.length + ":" + total + ":" + best.id;
    });
    var cmp = function (a, b) {
        if (a.score !== b.score)
            return b.score - a.score;
        if (a.cat !== b.cat)
            return a.cat < b.cat ? -1 : 1;
        return b.viewers - a.viewers;
    };
    var sorted = DATA.slice(0, 1500).sort(cmp);
    var merged = mergeSort(DATA.slice(0, 600), cmp);
    var nativeSmall = DATA.slice(0, 600).sort(cmp);
    var same = true;
    for (var i = 0; i < merged.length; i++) {
        if (merged[i] !== nativeSmall[i]) {
            same = false;
            break;
        }
    }
    var top = sorted.slice(0, 5).map(function (x) { return x.id; });
    var running = 0, maxRun = 0, crossings = 0;
    var totals = new Array(DATA.length);
    for (i = 0; i < DATA.length; i++) {
        running += DATA[i].viewers % 7 === 0 ? -DATA[i].score : DATA[i].score;
        totals[i] = running;
        if (running > maxRun)
            maxRun = running;
        if (i && (totals[i - 1] < 0) !== (running < 0))
            crossings++;
    }
    var byLang = DATA.slice(0, 5000).filter(function (x) { return x.lang !== "en"; }).map(function (x) { return x.viewers; });
    var h = 0;
    for (i = 0; i < sorted.length; i += 3)
        h = (Math.imul(h, 31) + sorted[i].id) | 0;
    return [stats.slice(0, 3).join(" "), names.length, same, top.join(","), running, maxRun, crossings, byLang.length, Math.max.apply(null, byLang.slice(0, 500)), h];
}
