var hot = 60;

function encodeComponent(s) {
    return encodeURIComponent(s).replace(/%20/g, "+").replace(/[!'()*]/g, function (c) {
        return "%" + c.charCodeAt(0).toString(16).toUpperCase();
    });
}
function decodeComponent(s) {
    return decodeURIComponent(s.replace(/\+/g, " "));
}

function stringify(obj, prefix, out) {
    out = out || [];
    var keys = Object.keys(obj).sort();
    for (var i = 0; i < keys.length; i++) {
        var k = keys[i], v = obj[k];
        var name = prefix ? prefix + "[" + k + "]" : k;
        if (Array.isArray(v)) {
            for (var j = 0; j < v.length; j++)
                out.push(encodeComponent(name + "[]") + "=" + encodeComponent(String(v[j])));
        } else if (v !== null && typeof v === "object")
            stringify(v, name, out);
        else if (v === null)
            out.push(encodeComponent(name));
        else if (v !== undefined)
            out.push(encodeComponent(name) + "=" + encodeComponent(String(v)));
    }
    return prefix ? out : out.join("&");
}

function parseQs(qs) {
    var res = {};
    if (qs.charAt(0) === "?")
        qs = qs.slice(1);
    if (!qs)
        return res;
    var pairs = qs.split("&");
    for (var i = 0; i < pairs.length; i++) {
        if (!pairs[i])
            continue;
        var eq = pairs[i].indexOf("=");
        var key = decodeComponent(eq < 0 ? pairs[i] : pairs[i].slice(0, eq));
        var val = eq < 0 ? null : decodeComponent(pairs[i].slice(eq + 1));
        var path = [];
        var m = /^([^\[]*)((?:\[[^\]]*\])*)$/.exec(key);
        path.push(m[1]);
        m[2].replace(/\[([^\]]*)\]/g, function (_, p) { path.push(p); return ""; });
        var cur = res;
        for (var j = 0; j < path.length; j++) {
            var last = j === path.length - 1;
            var p = path[j];
            var nextIsArray = !last && path[j + 1] === "";
            if (p === "" && j > 0) {
                break;
            }
            if (last)
                cur[p] = p in cur ? [].concat(cur[p], val) : val;
            else if (nextIsArray) {
                cur[p] = cur[p] || [];
                if (j + 1 === path.length - 1)
                    cur[p].push(val);
                break;
            } else
                cur = cur[p] = cur[p] || {};
        }
    }
    return res;
}

function test() {
    var r = [];
    r.push(encodeComponent("a b&c=d/e?f#g+h"), encodeComponent("caf\u00e9 \u20ac \ud83d\ude00"), encodeComponent("!'()*~-_."));
    r.push(decodeComponent("a+b%26c%3Dd%2Fe"), decodeComponent("caf%C3%A9+%E2%82%AC+%F0%9F%98%80") === "caf\u00e9 \u20ac \ud83d\ude00");
    var obj = { q: "hello world", page: 2, tags: ["a", "b c", "d&e"], filter: { lang: "en", range: { min: 1, max: 9 } }, flag: null, skip: undefined, empty: "" };
    var qs = stringify(obj);
    r.push(qs);
    r.push(JSON.stringify(parseQs(qs)));
    r.push(JSON.stringify(parseQs("?a=1&a=2&a=3&b&c=&d[x]=1&d[y]=2&e[]=7&e[]=8")));
    var errs = [];
    ["%E0%A4%A", "%", "%ZZ", "%C3%28"].forEach(function (bad) {
        try { decodeURIComponent(bad); errs.push("ok"); } catch (e) { errs.push(e instanceof URIError ? "URIError" : "other"); }
    });
    r.push(errs.join(","));
    var all = [];
    for (var c = 0; c < 128; c++)
        all.push(String.fromCharCode(c));
    var enc = encodeURIComponent(all.join(""));
    var enc2 = encodeURI("http://x.y/a b?q=\u00e9#f");
    r.push(enc.length, enc.slice(0, 60), enc2, decodeURI("%41%20%2f%3f"), escape("a b\u00e9\u20ac"), unescape("%u20AC%E9%41"));
    var h = 0;
    for (var i = 0; i < 60; i++) {
        var s = "";
        for (var k = 0; k < 8; k++)
            s += String.fromCharCode(32 + ((i * 37 + k * 11) % 95)) + (k % 3 === 0 ? "\u00e9" : "");
        var back = decodeComponent(encodeComponent(s));
        if (back !== s)
            h++;
        h += encodeComponent(s).length;
    }
    r.push(h);
    return r;
}
