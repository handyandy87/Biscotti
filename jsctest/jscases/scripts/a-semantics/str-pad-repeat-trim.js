function test() {
    var r = [];
    r.push("5".padStart(3, "0"), "5".padEnd(3, "0"), "abc".padStart(10, "12"), "abc".padEnd(10, "12"), "abc".padStart(2), "abc".padStart(6), "abc".padEnd(6, ""), "abc".padStart(5, undefined), "abc".padStart(NaN, "x"), "abc".padStart(-1, "x"), "abc".padStart(5.9, "x"), "\u20ac".padStart(3, "\u00e9"));
    r.push("ab".repeat(3), "ab".repeat(0), "".repeat(1000).length, "x".repeat(2.9), "-".repeat("3"), "abc".repeat(1).length);
    try { "a".repeat(-1); } catch (e) { r.push(e.constructor.name); }
    try { "a".repeat(Infinity); } catch (e) { r.push(e.constructor.name); }
    try { "a".repeat(2 ** 31); } catch (e) { r.push(e.constructor.name); }
    var ws = " \t\n\r\v\f\u00a0\u1680\u2000\u200a\u2028\u2029\u202f\u205f\u3000\ufeff";
    r.push((ws + "x" + ws).trim() === "x", (ws + "x" + ws).trimStart().length, (ws + "x" + ws).trimEnd().length, ws.trim().length, "\u200bx\u200b".trim().length, "\u180ex".trim().length, "\u0085x".trim().length);
    r.push("  a b  ".trim(), "  a b  ".trimStart(), "  a b  ".trimEnd(), "".trim(), "x".trimStart === "x".trimLeft, "x".trimEnd === "x".trimRight);
    var t = [];
    for (var i = 0; i < 40; i++)
        t.push(String(i).padStart(3, "_") + String(i * i).padEnd(5, "."));
    r.push(t.join("").length, t[39]);
    var big = "ab".repeat(5000);
    r.push(big.length, big.charCodeAt(9999), big.padEnd(10005, "xyz").slice(-6));
    return r;
}
var hot = 60;
