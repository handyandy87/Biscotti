function test() {
    var r = [];
    var all = "";
    for (var i = 0; i < 256; i++)
        all += String.fromCharCode(i);
    var up = all.toUpperCase(), lo = all.toLowerCase();
    var du = [], dl = [];
    for (var i = 0; i < 256; i++) {
        if (up.charCodeAt(i) !== i && up.length === 256)
            du.push(i + ">" + up.charCodeAt(i));
        if (lo.charCodeAt(i) !== i)
            dl.push(i + ">" + lo.charCodeAt(i));
    }
    r.push(up.length, lo.length, du.join(), dl.join());
    r.push("Hello World".toUpperCase(), "Hello World".toLowerCase(), "\u00e9\u00e0\u00fc".toUpperCase(), "\u00c9\u00c0\u00dc".toLowerCase(), "\u00df".toUpperCase(), "\u00ff".toUpperCase(), "\u00b5".toUpperCase(), "\u00ff".toUpperCase().length);
    r.push("ab\u20acc".toUpperCase(), "AB\u20acC".toLowerCase(), "\u0130".toLowerCase().length, "\u03a3".toLowerCase(), "i".toUpperCase(), "\u0131".toUpperCase(), "\ud83d\ude00a".toUpperCase().length);
    r.push("Mixed CASE 123".toUpperCase() + "|" + "Mixed CASE 123".toLowerCase());
    r.push("\u00c0" < "\u00e0", "\u00c0".toLowerCase() === "\u00e0", "\u00df".length, "\ufb01".toUpperCase().length);
    return r;
}
var hot = 40;
