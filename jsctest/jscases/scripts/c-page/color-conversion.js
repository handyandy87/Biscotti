var hot = 20;

function rgbToHsl(r, g, b) {
    r /= 255; g /= 255; b /= 255;
    var max = Math.max(r, g, b), min = Math.min(r, g, b);
    var l = (max + min) / 2, h = 0, s = 0;
    if (max !== min) {
        var d = max - min;
        s = l > 0.5 ? d / (2 - max - min) : d / (max + min);
        if (max === r)
            h = (g - b) / d + (g < b ? 6 : 0);
        else if (max === g)
            h = (b - r) / d + 2;
        else
            h = (r - g) / d + 4;
        h *= 60;
    }
    return [Math.round(h) % 360, Math.round(s * 100), Math.round(l * 100)];
}

function hslToRgb(h, s, l) {
    s /= 100; l /= 100;
    var c = (1 - Math.abs(2 * l - 1)) * s;
    var hp = (h % 360) / 60;
    var x = c * (1 - Math.abs(hp % 2 - 1));
    var rgb;
    if (hp < 1) rgb = [c, x, 0];
    else if (hp < 2) rgb = [x, c, 0];
    else if (hp < 3) rgb = [0, c, x];
    else if (hp < 4) rgb = [0, x, c];
    else if (hp < 5) rgb = [x, 0, c];
    else rgb = [c, 0, x];
    var m = l - c / 2;
    return rgb.map(function (v) { return Math.round((v + m) * 255); });
}

function rgbToHsv(r, g, b) {
    var max = Math.max(r, g, b), min = Math.min(r, g, b), d = max - min;
    var h = 0;
    if (d) {
        if (max === r) h = ((g - b) / d + 6) % 6;
        else if (max === g) h = (b - r) / d + 2;
        else h = (r - g) / d + 4;
    }
    return [Math.round(h * 60), Math.round(max ? d / max * 100 : 0), Math.round(max / 255 * 100)];
}

function toHex(r, g, b) {
    return "#" + [r, g, b].map(function (v) { return ("0" + v.toString(16)).slice(-2); }).join("");
}
function fromHex(s) {
    s = s.replace("#", "");
    if (s.length === 3)
        s = s[0] + s[0] + s[1] + s[1] + s[2] + s[2];
    var n = parseInt(s, 16);
    return [(n >> 16) & 255, (n >> 8) & 255, n & 255];
}

function mix(a, b, t) {
    return a.map(function (v, i) { return Math.round(v + (b[i] - v) * t); });
}
function luma(c) {
    return (c[0] * 2126 + c[1] * 7152 + c[2] * 722 + 5000) / 10000 | 0;
}
function cmyk(r, g, b) {
    var k = 1 - Math.max(r, g, b) / 255;
    if (k === 1)
        return [0, 0, 0, 100];
    return [(1 - r / 255 - k) / (1 - k), (1 - g / 255 - k) / (1 - k), (1 - b / 255 - k) / (1 - k), k].map(function (v) { return Math.round(v * 100); });
}

function test() {
    var r = [];
    var known = [[255, 0, 0], [0, 255, 0], [0, 0, 255], [255, 255, 255], [0, 0, 0], [128, 128, 128], [255, 200, 100], [12, 34, 56]];
    r.push(known.map(function (c) { return rgbToHsl(c[0], c[1], c[2]).join("/"); }).join(" "));
    r.push(known.map(function (c) { return rgbToHsv(c[0], c[1], c[2]).join("/"); }).join(" "));
    r.push(known.map(function (c) { return toHex(c[0], c[1], c[2]); }).join(","));
    r.push(fromHex("#fa0").join(","), fromHex("0a1b2c").join(","), cmyk(255, 128, 0).join("/"), cmyk(0, 0, 0).join("/"));
    var drift = 0, maxd = 0, h = 0, hexBad = 0;
    for (var rr = 0; rr < 256; rr += 37)
        for (var g = 0; g < 256; g += 43)
            for (var b = 0; b < 256; b += 64) {
                var hsl = rgbToHsl(rr, g, b);
                var back = hslToRgb(hsl[0], hsl[1], hsl[2]);
                var d = Math.abs(back[0] - rr) + Math.abs(back[1] - g) + Math.abs(back[2] - b);
                drift += d;
                maxd = Math.max(maxd, d);
                var hx = toHex(rr, g, b);
                if (fromHex(hx).join() !== [rr, g, b].join())
                    hexBad++;
                h = (Math.imul(h, 31) + hsl[0] * 10000 + hsl[1] * 100 + hsl[2] + luma([rr, g, b])) | 0;
            }
    r.push(drift, maxd, hexBad, h);
    r.push(mix([0, 0, 0], [255, 255, 255], 0.5).join(","), mix([10, 20, 30], [250, 100, 0], 0.25).join(","), hslToRgb(0, 100, 50).join(","), hslToRgb(240, 50, 25).join(","), luma([255, 255, 255]));
    return r;
}
