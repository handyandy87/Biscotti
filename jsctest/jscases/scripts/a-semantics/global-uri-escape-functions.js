function test() {
    var r = [];
    var inputs = ["abc", "a b", "a+b=c&d", "\u00e9", "\u20ac", "\ud83d\ude00", "/path?q=1#h", "~!*()'", "-_.", "\u0000\u001f\u007f", "100%", "caf\u00e9 \u00fc", "\uffff", "\u0080\u07ff\u0800"];
    r.push(inputs.map(encodeURIComponent).join(" "), inputs.map(encodeURI).join(" "), inputs.map(escape).join(" "));
    r.push(inputs.map(function (s) { return decodeURIComponent(encodeURIComponent(s)) === s; }).join(), inputs.map(function (s) { return unescape(escape(s)) === s; }).join());
    function E(f) {
        try { return f(); } catch (e) { return e.constructor.name; }
    }
    r.push(E(function () { return encodeURIComponent("\ud83d"); }), E(function () { return encodeURIComponent("\ude00"); }), E(function () { return encodeURI("\ud83dx"); }), E(function () { return decodeURIComponent("%"); }), E(function () { return decodeURIComponent("%zz"); }), E(function () { return decodeURIComponent("%E0%A4%A"); }), E(function () { return decodeURIComponent("%C0%80"); }), E(function () { return decodeURIComponent("%ED%A0%80"); }), E(function () { return decodeURIComponent("%F4%90%80%80"); }), E(function () { return decodeURIComponent("%80"); }));
    r.push(decodeURIComponent("%41%42%43"), decodeURIComponent("%E2%82%AC"), decodeURIComponent("%F0%9F%98%80").length, decodeURIComponent("a%20b+c"), decodeURI("%41%2F%3F%23%26"), decodeURIComponent("%41%2F%3F%23%26"), decodeURI("%7e%7E"), unescape("%u0041%u20AC%41%zz%u12"), unescape("%"), escape("\u00ff\u0100\u0000"), escape("@*_+-./"), unescape("%E9").charCodeAt(0));
    var urls = ["http://a.b/c d?e=f g&h=\u00e9#x y", "https://x.y/\u20ac"];
    r.push(urls.map(encodeURI).join(" "), urls.map(function (u) { return decodeURI(encodeURI(u)) === u; }).join());
    var all = "";
    for (var i = 0; i < 128; i++)
        all += String.fromCharCode(i);
    r.push(encodeURIComponent(all).length, encodeURI(all).length, escape(all).length, encodeURIComponent(all).replace(/%[0-9A-F]{2}/g, "").length);
    var qs = { a: "1 2", b: "\u00e9&=", c: "" };
    var built = Object.keys(qs).map(function (k) { return encodeURIComponent(k) + "=" + encodeURIComponent(qs[k]); }).join("&");
    var parsed = {};
    built.split("&").forEach(function (p) { var kv = p.split("="); parsed[decodeURIComponent(kv[0])] = decodeURIComponent(kv[1]); });
    r.push(built, JSON.stringify(parsed) === JSON.stringify(qs));
    r.push(parseInt === Number.parseInt, parseFloat === Number.parseFloat, isFinite("5"), Number.isFinite("5"), typeof globalThis, typeof NaN, typeof Infinity, typeof undefined, Object.getOwnPropertyDescriptor(globalThis, "NaN").writable, Object.getOwnPropertyDescriptor(globalThis, "undefined").configurable, (function () { var undefined = 5; return undefined; })(), (function () { return void 0 === undefined; })());
    return r;
}
var hot = 40;
