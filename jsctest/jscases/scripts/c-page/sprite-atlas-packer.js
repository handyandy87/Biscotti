var hot = 25;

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

function MaxRects(w, h) {
    this.w = w;
    this.h = h;
    this.free = [{ x: 0, y: 0, w: w, h: h }];
}
MaxRects.prototype.insert = function (rw, rh) {
    var best = null, bestShort = 1e9, bestLong = 1e9;
    for (var i = 0; i < this.free.length; i++) {
        var f = this.free[i];
        if (f.w >= rw && f.h >= rh) {
            var dw = f.w - rw, dh = f.h - rh;
            var sh = Math.min(dw, dh), lg = Math.max(dw, dh);
            if (sh < bestShort || (sh === bestShort && lg < bestLong)) {
                best = { x: f.x, y: f.y, w: rw, h: rh };
                bestShort = sh;
                bestLong = lg;
            }
        }
    }
    if (!best)
        return null;
    var out = [];
    for (i = 0; i < this.free.length; i++) {
        var fr = this.free[i];
        if (best.x >= fr.x + fr.w || best.x + best.w <= fr.x || best.y >= fr.y + fr.h || best.y + best.h <= fr.y) {
            out.push(fr);
            continue;
        }
        if (best.x > fr.x)
            out.push({ x: fr.x, y: fr.y, w: best.x - fr.x, h: fr.h });
        if (best.x + best.w < fr.x + fr.w)
            out.push({ x: best.x + best.w, y: fr.y, w: fr.x + fr.w - best.x - best.w, h: fr.h });
        if (best.y > fr.y)
            out.push({ x: fr.x, y: fr.y, w: fr.w, h: best.y - fr.y });
        if (best.y + best.h < fr.y + fr.h)
            out.push({ x: fr.x, y: best.y + best.h, w: fr.w, h: fr.y + fr.h - best.y - best.h });
    }
    this.free = out.filter(function (a, ai) {
        for (var j = 0; j < out.length; j++) {
            if (j === ai)
                continue;
            var b = out[j];
            if (a.x >= b.x && a.y >= b.y && a.x + a.w <= b.x + b.w && a.y + a.h <= b.y + b.h && (j < ai || !(b.x >= a.x && b.y >= a.y && b.x + b.w <= a.x + a.w && b.y + b.h <= a.y + a.h)))
                return false;
        }
        return true;
    });
    return best;
};

function shelfPack(sizes, width) {
    var x = 0, y = 0, rowH = 0, out = [];
    sizes.forEach(function (s) {
        if (x + s.w > width) {
            y += rowH;
            x = 0;
            rowH = 0;
        }
        out.push({ x: x, y: y, w: s.w, h: s.h, id: s.id });
        x += s.w;
        rowH = Math.max(rowH, s.h);
    });
    return { rects: out, height: y + rowH };
}

function overlaps(rects) {
    var n = 0;
    for (var i = 0; i < rects.length; i++)
        for (var j = i + 1; j < rects.length; j++) {
            var a = rects[i], b = rects[j];
            if (a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h)
                n++;
        }
    return n;
}

function test() {
    var rand = rng(4);
    var sizes = [];
    for (var i = 0; i < 50; i++)
        sizes.push({ id: i, w: 8 + Math.floor(rand() * 7) * 8, h: 8 + Math.floor(rand() * 7) * 8 });
    var sorted = sizes.slice().sort(function (a, b) { return b.h - a.h || b.w - a.w || a.id - b.id; });
    var area = sizes.reduce(function (s, r) { return s + r.w * r.h; }, 0);
    var shelf = shelfPack(sorted, 256);
    var mr = new MaxRects(256, 512);
    var placed = [];
    var failed = 0;
    sorted.forEach(function (s) {
        var p = mr.insert(s.w, s.h);
        if (p) {
            p.id = s.id;
            placed.push(p);
        } else
            failed++;
    });
    var usedH = 0;
    placed.forEach(function (p) { usedH = Math.max(usedH, p.y + p.h); });
    var inside = placed.every(function (p) { return p.x >= 0 && p.y >= 0 && p.x + p.w <= 256 && p.y + p.h <= 512; });
    var h = 0;
    placed.forEach(function (p) { h = (Math.imul(h, 31) + p.x * 1000 + p.y + p.id * 7) | 0; });
    return [area, shelf.height, overlaps(shelf.rects), placed.length, failed, usedH, overlaps(placed), inside, mr.free.length, h, placed.slice(0, 3).map(function (p) { return p.x + "," + p.y; }).join(" ")];
}
