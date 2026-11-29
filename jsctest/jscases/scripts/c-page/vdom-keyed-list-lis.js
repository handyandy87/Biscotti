var hot = 20;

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

function lis(arr) {
    var tails = [], tailIdx = [], prev = new Array(arr.length);
    for (var i = 0; i < arr.length; i++) {
        if (arr[i] < 0)
            continue;
        var lo = 0, hi = tails.length;
        while (lo < hi) {
            var mid = (lo + hi) >> 1;
            if (tails[mid] < arr[i])
                lo = mid + 1;
            else
                hi = mid;
        }
        tails[lo] = arr[i];
        tailIdx[lo] = i;
        prev[i] = lo > 0 ? tailIdx[lo - 1] : -1;
    }
    var out = [];
    var k = tailIdx.length ? tailIdx[tailIdx.length - 1] : -1;
    while (k >= 0) {
        out.push(k);
        k = prev[k];
    }
    return out.reverse();
}

function reconcile(oldKeys, newKeys, dom) {
    var stats = { remove: 0, insert: 0, move: 0, keep: 0 };
    var newSet = {};
    for (var i = 0; i < newKeys.length; i++)
        newSet[newKeys[i]] = i;
    var oldIndexOfNew = new Array(newKeys.length);
    for (i = 0; i < newKeys.length; i++)
        oldIndexOfNew[i] = -1;
    var oldPos = {};
    for (i = 0; i < oldKeys.length; i++)
        oldPos[oldKeys[i]] = i;
    for (i = 0; i < oldKeys.length; i++) {
        var key = oldKeys[i];
        if (newSet[key] === undefined) {
            dom.splice(dom.indexOf(key), 1);
            stats.remove++;
        } else
            oldIndexOfNew[newSet[key]] = oldPos[key];
    }
    var stable = {};
    var seq = lis(oldIndexOfNew);
    for (i = 0; i < seq.length; i++)
        stable[seq[i]] = true;
    for (i = newKeys.length - 1; i >= 0; i--) {
        var nk = newKeys[i];
        var after = i + 1 < newKeys.length ? dom.indexOf(newKeys[i + 1]) : dom.length;
        if (oldIndexOfNew[i] < 0) {
            dom.splice(after, 0, nk);
            stats.insert++;
        } else if (!stable[i]) {
            dom.splice(dom.indexOf(nk), 1);
            after = i + 1 < newKeys.length ? dom.indexOf(newKeys[i + 1]) : dom.length;
            dom.splice(after, 0, nk);
            stats.move++;
        } else
            stats.keep++;
    }
    return stats;
}

function test() {
    var rand = rng(2024);
    var oldKeys = [];
    for (var i = 0; i < 120; i++)
        oldKeys.push("k" + i);
    var dom = oldKeys.slice();
    var sums = { remove: 0, insert: 0, move: 0, keep: 0 };
    var good = 0;
    var next = 1000;
    for (var round = 0; round < 10; round++) {
        var nk = oldKeys.slice();
        var mode = round % 4;
        if (mode === 0) {
            for (i = 0; i < 20; i++) {
                var a = Math.floor(rand() * nk.length), b = Math.floor(rand() * nk.length);
                var t = nk[a]; nk[a] = nk[b]; nk[b] = t;
            }
        } else if (mode === 1) {
            nk.reverse();
        } else if (mode === 2) {
            for (i = 0; i < 15; i++)
                nk.splice(Math.floor(rand() * nk.length), 1);
            for (i = 0; i < 25; i++)
                nk.splice(Math.floor(rand() * (nk.length + 1)), 0, "n" + next++);
        } else {
            nk = nk.slice(30).concat(nk.slice(0, 30));
        }
        var st = reconcile(oldKeys, nk, dom);
        for (var s in st)
            sums[s] += st[s];
        if (dom.join(",") === nk.join(","))
            good++;
        oldKeys = nk;
    }
    return [good, sums.remove, sums.insert, sums.move, sums.keep, dom.length, dom.slice(0, 5).join(","), lis([3, 1, 2, -1, 5, 4, 6]).join(",")];
}
