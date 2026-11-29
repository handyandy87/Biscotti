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

var WIDTHS = { i: 3, l: 3, j: 3, t: 4, f: 4, r: 4, " ": 4, ".": 3, ",": 3, m: 12, w: 11, M: 12, W: 13 };
function width(s) {
    var w = 0;
    for (var i = 0; i < s.length; i++) {
        var c = s[i];
        w += WIDTHS[c] || (c >= "A" && c <= "Z" ? 8 : 7);
    }
    return w;
}

function wrap(text, max) {
    var words = text.split(/\s+/).filter(Boolean);
    var lines = [];
    var cur = "";
    words.forEach(function (w) {
        while (width(w) > max) {
            var cut = w.length;
            while (cut > 1 && width(w.slice(0, cut)) > max)
                cut--;
            if (cur) {
                lines.push(cur);
                cur = "";
            }
            lines.push(w.slice(0, cut));
            w = w.slice(cut);
        }
        var trial = cur ? cur + " " + w : w;
        if (width(trial) <= max)
            cur = trial;
        else {
            lines.push(cur);
            cur = w;
        }
    });
    if (cur)
        lines.push(cur);
    return lines;
}

function ellipsize(s, max) {
    if (width(s) <= max)
        return s;
    var lo = 0, hi = s.length;
    while (lo < hi) {
        var mid = (lo + hi + 1) >> 1;
        if (width(s.slice(0, mid)) + width("...") <= max)
            lo = mid;
        else
            hi = mid - 1;
    }
    return s.slice(0, lo).replace(/\s+$/, "") + "...";
}

function test() {
    var rand = rng(15);
    var syl = ["stream", "i", "will", "mm", "watch", "the", "raid", "of", "fjord", "lil", "w", "Wow", "supercalifragilistic", "ok", "GG"];
    var words = [];
    for (var i = 0; i < 150; i++)
        words.push(syl[Math.floor(rand() * syl.length)]);
    var text = words.join(" ");
    var r = [text.length, width(text)];
    [60, 120, 300].forEach(function (max) {
        var lines = wrap(text, max);
        var ok = lines.every(function (l) { return width(l) <= max; });
        var rebuilt = lines.join(" ").split(" ").join("");
        r.push(max + ":" + lines.length + ":" + ok + ":" + (rebuilt === text.split(" ").join("")) + ":" + lines[0]);
    });
    var cuts = [20, 50, 77, 100, 1000].map(function (m) { return ellipsize(text.slice(0, 120), m); });
    r.push(cuts.map(function (c) { return c.length; }).join(","), cuts[1], cuts[2]);
    r.push(ellipsize("short", 100), ellipsize("", 5), ellipsize("abcdef", 3), wrap("", 10).length, wrap("a b c", 1).join("|"));
    return r;
}
