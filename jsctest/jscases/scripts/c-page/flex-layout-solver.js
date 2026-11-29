var hot = 40;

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

function genNode(rand, depth) {
    var n = {
        dir: rand() < 0.5 ? "row" : "column",
        grow: Math.floor(rand() * 4),
        basis: rand() < 0.5 ? 10 + Math.floor(rand() * 60) : -1,
        pad: Math.floor(rand() * 5),
        gap: Math.floor(rand() * 4),
        kids: []
    };
    if (depth > 0) {
        var nk = Math.floor(rand() * 4);
        for (var i = 0; i < nk; i++)
            n.kids.push(genNode(rand, depth - 1));
    }
    return n;
}

function layout(node, x, y, w, h, out) {
    node.rect = [x, y, w, h];
    out.push(node);
    var kids = node.kids;
    if (!kids.length)
        return;
    var row = node.dir === "row";
    var inner = row ? w - 2 * node.pad : h - 2 * node.pad;
    var cross = row ? h - 2 * node.pad : w - 2 * node.pad;
    inner -= node.gap * (kids.length - 1);
    var fixed = 0, grow = 0;
    kids.forEach(function (k) {
        fixed += k.basis < 0 ? 0 : k.basis;
        grow += k.grow;
    });
    var free = Math.max(0, inner - fixed);
    var sizes = kids.map(function (k) {
        var base = k.basis < 0 ? 0 : k.basis;
        return base + (grow ? Math.floor(free * k.grow / grow) : 0);
    });
    var used = sizes.reduce(function (a, b) { return a + b; }, 0);
    var rest = grow ? inner - used : 0;
    for (var i = 0; rest > 0 && i < kids.length; i = (i + 1) % kids.length) {
        if (kids[i].grow) {
            sizes[i]++;
            rest--;
        }
    }
    if (inner < fixed) {
        var scale = inner / fixed;
        sizes = sizes.map(function (s) { return Math.floor(s * Math.max(scale, 0)); });
    }
    var pos = node.pad;
    kids.forEach(function (k, idx) {
        var size = sizes[idx];
        if (row)
            layout(k, x + pos, y + node.pad, size, Math.max(cross, 0), out);
        else
            layout(k, x + node.pad, y + pos, Math.max(cross, 0), size, out);
        pos += size + node.gap;
    });
}

function test() {
    var rand = rng(2468);
    var h = 0, total = 0, outOfBounds = 0, zero = 0;
    var first = "";
    for (var round = 0; round < 8; round++) {
        var tree = genNode(rand, 4);
        tree.grow = 0;
        tree.basis = -1;
        var out = [];
        layout(tree, 0, 0, 1280, 720, out);
        total += out.length;
        out.forEach(function (n) {
            var r = n.rect;
            if (r[0] < 0 || r[1] < 0 || r[0] + r[2] > 1280 || r[1] + r[3] > 720)
                outOfBounds++;
            if (r[2] === 0 || r[3] === 0)
                zero++;
            h = (Math.imul(h, 31) + r[0] * 7 + r[1] * 13 + r[2] * 17 + r[3]) | 0;
        });
        if (round === 0)
            first = out.slice(0, 4).map(function (n) { return n.rect.join(","); }).join(" ");
    }
    var simple = { dir: "row", grow: 0, basis: -1, pad: 3, gap: 2, kids: [{ dir: "row", grow: 1, basis: -1, pad: 0, gap: 0, kids: [] }, { dir: "row", grow: 1, basis: 10, pad: 0, gap: 0, kids: [] }, { dir: "row", grow: 2, basis: -1, pad: 0, gap: 0, kids: [] }] };
    var so = [];
    layout(simple, 0, 0, 100, 40, so);
    return [total, outOfBounds, zero, h, first, so.map(function (n) { return n.rect.join(","); }).join(" ")];
}
