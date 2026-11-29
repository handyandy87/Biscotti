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

var KEYWORDS = { "var": 1, "let": 1, "const": 1, "function": 1, "return": 1, "if": 1, "else": 1, "for": 1, "while": 1, "new": 1, "typeof": 1 };

var TOKEN = /(?<ws>\s+)|(?<lcomment>\/\/[^\n]*)|(?<bcomment>\/\*[\s\S]*?\*\/)|(?<template>`(?:[^`\\]|\\.)*`)|(?<string>"(?:[^"\\\n]|\\.)*"|'(?:[^'\\\n]|\\.)*')|(?<number>0[xX][0-9a-fA-F]+|\d+\.?\d*(?:[eE][+-]?\d+)?)|(?<ident>[A-Za-z_$][\w$]*)|(?<op>===|!==|=>|\+\+|--|&&|\|\||<=|>=|==|!=|[-+*\/%<>=!&|^~?:])|(?<punct>[{}()\[\];,.])/y;

function genSource(rand) {
    var names = ["alpha", "beta", "gamma", "delta", "x", "y", "count", "$el", "_priv"];
    var lines = [];
    for (var i = 0; i < 40; i++) {
        var n = names[Math.floor(rand() * names.length)];
        switch (Math.floor(rand() * 7)) {
        case 0: lines.push("var " + n + " = " + Math.floor(rand() * 1000) + ";"); break;
        case 1: lines.push("const " + n + " = \"s" + i + "\" + 'q\\'' + `t${i}`;"); break;
        case 2: lines.push("function " + n + i + "(a, b) { return a === b ? a + 0x1F : b * 2.5e3; }"); break;
        case 3: lines.push("// comment " + i + " with 'quotes'"); break;
        case 4: lines.push("if (" + n + " >= " + i + " && !" + n + ") { " + n + "++; } else { " + n + " -= 1; }"); break;
        case 5: lines.push("/* block " + i + "\n   spans lines */ " + n + " = " + n + " => " + n + " || 0;"); break;
        default: lines.push("for (let k = 0; k < " + i + "; k++) arr[k].push(new Thing(" + n + ", 3.14));");
        }
    }
    return lines.join("\n");
}

function tokenize(src) {
    var toks = [];
    TOKEN.lastIndex = 0;
    while (TOKEN.lastIndex < src.length) {
        var start = TOKEN.lastIndex;
        var m = TOKEN.exec(src);
        if (!m) {
            toks.push(["bad", src[start]]);
            TOKEN.lastIndex = start + 1;
            continue;
        }
        var g = m.groups;
        var type = null;
        for (var k in g) {
            if (g[k] !== undefined) {
                type = k;
                break;
            }
        }
        if (type === "ident" && KEYWORDS[m[0]] === 1)
            type = "keyword";
        toks.push([type, m[0]]);
    }
    return toks;
}

function test() {
    var rand = rng(321);
    var src = genSource(rand);
    var toks = tokenize(src);
    var counts = {};
    var h = 0;
    var depth = 0, maxDepth = 0, lines = 1;
    for (var i = 0; i < toks.length; i++) {
        var t = toks[i];
        counts[t[0]] = (counts[t[0]] || 0) + 1;
        if (t[0] !== "ws") {
            for (var k = 0; k < t[1].length; k++)
                h = Math.imul(h ^ t[1].charCodeAt(k), 16777619);
        }
        if (t[1] === "{" || t[1] === "(" || t[1] === "[")
            maxDepth = Math.max(maxDepth, ++depth);
        else if (t[1] === "}" || t[1] === ")" || t[1] === "]")
            depth--;
        if (t[0] === "ws" || t[0] === "bcomment")
            lines += t[1].split("\n").length - 1;
    }
    var named = /(?<year>\d{4})-(?<month>\d{2})-(?<day>\d{2})/.exec("on 2024-03-09 then");
    var swapped = "2024-03-09".replace(/(?<y>\d+)-(?<m>\d+)-(?<d>\d+)/, "$<d>/$<m>/$<y>");
    var fn = "2024-03-09".replace(/(?<y>\d+)-(?<m>\d+)/, function () {
        var gr = arguments[arguments.length - 1];
        return gr.m + "." + gr.y;
    });
    return [src.length, toks.length, Object.keys(counts).sort().map(function (k) { return k + "=" + counts[k]; }).join(","),
        h >>> 0, depth, maxDepth, lines, named.groups.year + named.groups.month + named.groups.day, named.index, swapped, fn,
        toks.slice(0, 6).map(function (t) { return t[0]; }).join(",")];
}
