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

function genCss(rand) {
    var sels = [".player", "#chat", "div > span", "a:hover", "ul li:nth-child(2n+1)", "[data-x=\"y\"]", ".a.b"];
    var props = ["color", "margin", "width", "background", "font-family", "transform", "--var-x", "border"];
    var out = [];
    for (var i = 0; i < 20; i++) {
        out.push(sels[Math.floor(rand() * sels.length)] + " {\n");
        var n = 1 + Math.floor(rand() * 4);
        for (var j = 0; j < n; j++) {
            var p = props[Math.floor(rand() * props.length)];
            var v;
            switch (Math.floor(rand() * 6)) {
            case 0: v = "#" + (Math.floor(rand() * 0xffffff)).toString(16); break;
            case 1: v = (rand() * 100).toFixed(1) + "px " + Math.floor(rand() * 9) + "em"; break;
            case 2: v = "\"Helvetica Neue\", sans-serif"; break;
            case 3: v = "translate(" + Math.floor(rand() * 50) + "px, -" + Math.floor(rand() * 50) + "%)"; break;
            case 4: v = "calc(100% - " + Math.floor(rand() * 90) + "px) !important"; break;
            default: v = "url(img/a" + Math.floor(rand() * 9) + ".png)";
            }
            out.push("  " + p + ": " + v + ";" + (rand() < 0.2 ? " /* c" + j + " */" : "") + "\n");
        }
        out.push("}\n");
        if (rand() < 0.15)
            out.push("@media (max-width: " + Math.floor(rand() * 900) + "px) { .x { top: 0 } }\n");
    }
    return out.join("");
}

var RULES = [
    ["comment", /\/\*[\s\S]*?\*\//y],
    ["ws", /\s+/y],
    ["string", /"(?:[^"\\]|\\.)*"|'(?:[^'\\]|\\.)*'/y],
    ["hash", /#[0-9a-fA-F]+(?![\w-])/y],
    ["idhash", /#[\w-]+/y],
    ["dimension", /(?<num>[+-]?(?:\d+\.\d+|\d+|\.\d+))(?<unit>px|em|rem|%|vh|vw|s|ms)?/y],
    ["atkeyword", /@[\w-]+/y],
    ["url", /url\((?<path>[^)]*)\)/y],
    ["function", /(?<fname>[\w-]+)\(/y],
    ["ident", /--?[a-zA-Z_][\w-]*|[a-zA-Z_][\w-]*/y],
    ["delim", /[{}():;,.>\[\]=*+~!]/y]
];

function tokenize(src) {
    var pos = 0;
    var toks = [];
    outer:
    while (pos < src.length) {
        for (var i = 0; i < RULES.length; i++) {
            var re = RULES[i][1];
            re.lastIndex = pos;
            var m = re.exec(src);
            if (m) {
                var tok = { type: RULES[i][0], text: m[0] };
                if (m.groups)
                    tok.groups = m.groups;
                toks.push(tok);
                pos = re.lastIndex;
                continue outer;
            }
        }
        toks.push({ type: "error", text: src[pos] });
        pos++;
    }
    return toks;
}

function test() {
    var rand = rng(1717);
    var src = genCss(rand);
    var toks = tokenize(src);
    var counts = {};
    var units = {};
    var fnames = {};
    var h = 0x811c9dc5;
    for (var i = 0; i < toks.length; i++) {
        var t = toks[i];
        counts[t.type] = (counts[t.type] || 0) + 1;
        if (t.groups && t.groups.unit !== undefined)
            units[t.groups.unit] = (units[t.groups.unit] || 0) + 1;
        if (t.groups && t.groups.fname)
            fnames[t.groups.fname] = (fnames[t.groups.fname] || 0) + 1;
        var piece = t.type + ":" + t.text;
        for (var k = 0; k < piece.length; k++)
            h = Math.imul(h ^ piece.charCodeAt(k), 16777619);
    }
    var sticky = /b/y;
    sticky.lastIndex = 1;
    var r1 = sticky.test("abc"), idx1 = sticky.lastIndex;
    sticky.lastIndex = 0;
    var r2 = sticky.test("abc"), idx2 = sticky.lastIndex;
    var rebuilt = toks.map(function (t) { return t.text; }).join("");
    return [src.length, toks.length, Object.keys(counts).sort().map(function (k) { return k + "=" + counts[k]; }).join(","),
        Object.keys(units).sort().map(function (k) { return (k || "none") + "=" + units[k]; }).join(","), Object.keys(fnames).sort().join(","),
        rebuilt === src, h >>> 0, r1, idx1, r2, idx2];
}
